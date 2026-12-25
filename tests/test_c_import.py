#!/usr/bin/env python3
"""Programs that use C libraries: tests/c_import, and the ones in docs/c-import.md. They need libclang.

Usage: test_c_import.py path/to/gijk C-COMPILER

Each program runs at -O0 with sanitizers and at -O3, and must give what name.out says. The C code must compile without warnings.
A program is left out, with a message, when its library is not installed. In CI that is an error, except on Windows. math.gijk and shapes.gijk always run.
"""
import concurrent.futures, os, pathlib, re, subprocess, sys, tempfile

import sanitizer

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
HERE = pathlib.Path(__file__).resolve().parent
FILES = HERE / "c_import"
WINDOWS, MAC = os.name == "nt", sys.platform == "darwin"
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-g"]
WARNINGS = ["-Wall", "-Wextra", "-Werror", "-Wno-unused", "-Wno-type-limits", "-Wno-missing-field-initializers", "-Wno-unknown-warning-option"]
LINK = {"math": [], "zlib": ["-lz"], "sqlite3": ["-lsqlite3"], "shapes": None}

# What `gijk audit` says about shapes.h, which has one of everything.
LEFT_OUT = {
    "Gijk has no number like `long double`": "shape_long",
    "Gijk has no unions": "either, shape_either",
    "it is a macro that stands for code": "SHAPES_LIST",
    "it is a macro with parameters": "SHAPES_MAX",
    "it is a macro, but not for a number or a text": "SHAPES_API",
    "it is a variable": "shape_count",
    "it takes any number of values": "shape_print",
    "its field `e`: Gijk has no unions": "with_either",
    "its field `small` has only some bits": "bits",
}

# A program, and what the message must say.
WRONG = {
    "E0338 `nowhere.h` cannot be read": '@c_import("nowhere.h")\nextern "C":\n    fn a()\n\npub fn main():\n    print(1)\n',
    "E0339 no function `paint`": '@c_import("shapes.h")\nextern "C":\n    fn paint()\n\npub fn main():\n    print(1)\n',
    "E0339 any number of values": '@c_import("shapes.h")\nextern "C":\n    fn shape_print(format: c_str) -> c_int\n\npub fn main():\n    print(1)\n',
    "E0340 fn hidden_get(h: rawptr) -> c_int": '@c_import("shapes.h")\nextern "C":\n    fn hidden_get(h: i64) -> i64\n\npub fn main():\n    print(1)\n',
    "E0342 `@trusted`": '@c_import("shapes.h")\nextern "C":\n    fn hidden_new(n: c_int) -> rawptr\n\npub fn main():\n    print(hidden_new(1).is_null())\n',
}
STOP = '@c_import("shapes.h")\nextern "C":\n    fn shape_text_length(text: c_str, other: c_str) -> c_int\n\n@trusted\npub fn main():\n    print(shape_text_length("a\\0b", ""))\n'
FIX = '@c_import("shapes.h")\nextern "C":\n    fn hidden_get(p: i64) -> i64\n\n// Why.\n@trusted\npub fn main():\n    let h = hidden_new(5)\n    print(hidden_get(h))\n    hidden_free(h)\n'

def text(data): return data.decode("utf-8", "replace").replace("\r\n", "\n")

def run(command, cwd=None, env=None):
    ran = subprocess.run([str(c) for c in command], cwd=cwd, env=env, capture_output=True, timeout=120)
    return ran.returncode, text(ran.stdout), text(ran.stderr)

def has(library, temp):
    """Can the compiler use this header and library?"""
    probe = temp / f"has_{library}.c"
    probe.write_text(f"#include <{library}.h>\nint main(void) {{ return 0; }}\n")
    return run([CC, probe, *LINK[library], "-o", temp / f"has_{library}.exe"])[0] == 0

def standard(temp):
    probe = temp / "standard.c"
    probe.write_text("typeof(nullptr) *p = nullptr;\n")
    return next(f for f in ("-std=c23", "-std=c2x") if run([CC, f, "-fsyntax-only", probe])[0] == 0)

def program(name, temp, flag, env):
    temp = temp / name # each has its own gijk_rt.h
    temp.mkdir()
    c = temp / f"{name}.c"
    code, out, err = run([GIJK, "build", "--emit-c", "-o", c, f"{name}.gijk"], FILES)
    if code != 0: return [f"{name}: gijk build failed\n{out}{err}"]
    problems = []
    want = (0, (FILES / f"{name}.out").read_text(encoding="utf-8"), "")
    for mode in (["-O3"], ["-O0", *SANITIZE]):
        exe = temp / f"{name}{mode[0]}.exe"
        extra = [FILES / "shapes.c"] if name == "shapes" else LINK[name]
        code, out, err = run([CC, flag, *WARNINGS, "-fno-strict-aliasing", "-ffp-contract=off", *mode, f"-I{FILES}", c, *extra, *([] if WINDOWS else ["-lm"]), "-o", exe])
        if code != 0:
            problems.append(f"{name}, {mode[0]}: the C code does not compile\n{err[:3000]}")
            continue
        got = run([exe], env=env)
        if got != want: problems.append(f"{name}, {mode[0]}: wrong result\n--- got ---\n{got[1]}{got[2]}exit code {got[0]}\n--- want ---\n{want[1]}-----------")
    return problems

def messages(temp):
    problems = []
    for i, (want, source) in enumerate(WRONG.items()):
        file = temp / f"wrong{i}.gijk"
        file.write_text(source, encoding="utf-8")
        code, _, err = run([GIJK, "check", f"-I{FILES}", file])
        number, words = want.split(" ", 1)
        if code != 1 or re.findall(r"^error\[(E\d+)\]", err, re.M) != [number] or words not in err: problems.append(f"want {want}\n--- got ---\n{err}")

    code, out, _ = run([GIJK, "audit", "shapes.gijk"], FILES)
    left_out = dict(re.findall(r"^    left out, because (.*): (.*?)$", out, re.M))
    if code != 0 or left_out != LEFT_OUT or "4 trusted functions, 0 without a reason" not in out: problems.append(f"gijk audit shapes.gijk\n--- got ---\n{out}")
    silent = temp / "silent.gijk"
    silent.write_text(STOP, encoding="utf-8")
    code, out, _ = run([GIJK, "audit", f"-I{FILES}", silent])
    if code != 1 or "NO REASON" not in out: problems.append(f"gijk audit must ask for a reason\n--- got ---\n{out}")
    return problems

def with_library(temp):
    """gijk run and gijk fix with -I, -L and -l."""
    if WINDOWS: return []
    run([CC, "-c", FILES / "shapes.c", "-o", temp / "shapes.o"])
    run(["ar", "rcs", temp / "libshapes.a", temp / "shapes.o"])
    flags = [f"--cc={CC}", f"-I{FILES}", f"-L{temp}", "-lshapes"]
    problems = []
    stop = temp / "stop.gijk"
    stop.write_text(STOP, encoding="utf-8")
    code, out, err = run([GIJK, "run", *flags, stop])
    if code != 101 or "zero byte" not in err: problems.append(f"a text with a zero byte must stop the program\n--- got ---\n{out}{err}exit code {code}")
    fix = temp / "fix.gijk"
    fix.write_text(FIX, encoding="utf-8")
    code, out, err = run([GIJK, "fix", f"-I{FILES}", fix])
    ran = run([GIJK, "run", *flags, fix])
    if code != 0 or ran != (0, "5\n", ""): problems.append(f"gijk fix, then gijk run\n--- got ---\n{out}{err}{ran}\n{fix.read_text(encoding='utf-8')}")
    code, out, err = run([GIJK, "run", *flags[:-1], fix])
    if code != 1 or "-lname" not in err: problems.append(f"a missing library needs a hint\n--- got ---\n{err}")
    return problems

def guide(temp):
    """The files, the commands and the output of docs/c-import.md."""
    if WINDOWS or MAC: return []
    folder = temp / "guide"
    folder.mkdir()
    env = dict(os.environ, PATH=os.pathsep.join([str(GIJK.parent), os.environ["PATH"]]))
    problems = []
    for block in re.findall(r"^```\w*\n(.*?)^```$", (HERE.parent / "docs" / "c-import.md").read_text(encoding="utf-8"), re.M | re.S):
        if name := re.match(r"// (\w+\.gijk)\n", block): (folder / name[1]).write_text(block, encoding="utf-8")
        elif block.startswith("$ "):
            command, want = block[2:].split("\n", 1)
            ran = subprocess.run(command, shell=True, cwd=folder, env=env, capture_output=True, timeout=120)
            got = text(ran.stdout) + text(ran.stderr)
            if got.strip() != want.strip(): problems.append(f"c-import.md, {command}\n--- got ---\n{got}\n--- the page says ---\n{want}\n-----------")
    return problems

def main():
    env = sanitizer.environment(CC)
    with tempfile.TemporaryDirectory() as t, concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
        temp = pathlib.Path(t).resolve()
        flag = standard(temp)
        missing = [n for n in ("zlib", "sqlite3") if not has(n, temp)]
        jobs = [pool.submit(program, n, temp, flag, env) for n in LINK if n not in missing]
        jobs += [pool.submit(messages, temp), pool.submit(with_library, temp)]
        if "zlib" not in missing: jobs.append(pool.submit(guide, temp))
        problems = [p for j in jobs for p in j.result()]
    if os.environ.get("CI") and not WINDOWS: problems += [f"{m} must be installed here, so that its test runs" for m in missing]
    for p in problems: print(p)
    for m in missing: print(f"NOT TESTED: {m}, because it is not installed")
    print(f"{len(LINK) - len(missing)} programs that use C libraries, with {CC}: {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
