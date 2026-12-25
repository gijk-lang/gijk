#!/usr/bin/env python3
"""Runs every program in tests/run and the code blocks of docs/first-hour.md.

Usage: test_programs.py path/to/gijk C-COMPILER [part of a name]

Each program runs at -O0 with sanitizers, which also look for leaks, and at -O3. Both must give what the files next to
it say: name.out is the output, name.err an error that reached main (exit code 1), name.trap a stop (exit code 101).
The C code must compile without warnings.
"""
import concurrent.futures, os, pathlib, re, shutil, subprocess, sys, tempfile

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
ONLY = sys.argv[3] if len(sys.argv) > 3 else ""
HERE = pathlib.Path(__file__).resolve().parent
WINDOWS, MAC = os.name == "nt", sys.platform == "darwin"
WARNINGS = ["-Wall", "-Wextra", "-Werror", "-Wno-unused", "-Wno-type-limits", "-Wno-missing-field-initializers", "-Wno-unknown-warning-option", "-Wno-psabi", "-Wno-cast-function-type", "-Wno-infinite-recursion", "-Wno-maybe-uninitialized"]
MODES = {"O3": ["-O3"], "O0 with sanitizers": ["-O0", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]}

def standard():
    for flag in ("-std=c23", "-std=c2x"):
        with tempfile.TemporaryDirectory() as d:
            probe = pathlib.Path(d) / "p.c"
            probe.write_text("typeof(nullptr) *p = nullptr;\n")
            if subprocess.run([CC, flag, "-fsyntax-only", probe], capture_output=True).returncode == 0: return flag
    sys.exit(f"{CC} does not know C23")

def text(data): return data.decode("utf-8", "replace").replace("\r\n", "\n")

def expected(folder, name):
    read = lambda end: (folder / (name + end)).read_text(encoding="utf-8") if (folder / (name + end)).exists() else None
    err, trap = read(".err"), read(".trap")
    return read(".out"), err or trap or "", 1 if err else 101 if trap else 0

def check(folder, name, want, temp, flag):
    """Gives a list of problems."""
    temp = temp / name
    temp.mkdir()
    c = temp / f"{name}.c"
    made = subprocess.run([GIJK, "build", "--emit-c", "-o", c, f"{name}.gijk"], cwd=folder, capture_output=True)
    if made.returncode != 0: return [f"{name}: gijk build failed\n{text(made.stderr)}"]
    problems = []
    for mode, flags in MODES.items():
        if WINDOWS and mode != "O3": flags = ["-O0"]
        exe = temp / f"{name}-{mode[:2]}.exe"
        command = [CC, flag, *WARNINGS, "-ffp-contract=off", *flags, c, "-o", exe] + ([] if WINDOWS else ["-lm"])
        built = subprocess.run(command, capture_output=True)
        if built.returncode != 0:
            problems.append(f"{name}, {mode}: the C code does not compile\n{text(built.stderr)[:3000]}")
            continue
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=" + ("0" if MAC else "1"))
        try: ran = subprocess.run([exe], cwd=folder, capture_output=True, timeout=60, env=env)
        except subprocess.TimeoutExpired:
            problems.append(f"{name}, {mode}: still running after 60 seconds")
            continue
        got = text(ran.stdout), text(ran.stderr), ran.returncode
        if "\n  --> " not in want[1]: # the place of a full stack is not known with every compiler
            got = got[0], re.sub(r"^  --> .*\n", "", got[1], flags=re.M), got[2]
        for what, g, w in zip(("output", "error output", "exit code"), got, want):
            if g != w: problems.append(f"{name}, {mode}: wrong {what}\n--- got ---\n{g}\n--- want ---\n{w}\n-----------")
    return problems

def guide_programs(temp):
    """The code blocks of the guide. The block after a program with the first line "$ gijk run name" is what it shows."""
    guide = HERE.parent / "docs" / "first-hour.md"
    if not guide.exists(): return []
    folder = temp / "guide"
    folder.mkdir()
    names = []
    for kind, block in re.findall(r"^```(\w*)\n(.*?)^```$", guide.read_text(encoding="utf-8"), re.M | re.S):
        if kind == "gijk":
            name = re.match(r"// (\w+)\.gijk\n", block)
            if not name: sys.exit("first-hour.md: a program needs its file name in the first line:\n" + block)
            (folder / f"{name[1]}.gijk").write_text(block, encoding="utf-8")
        elif kind == "text" and (file := re.match(r"(\w+\.txt):\n", block)):
            (folder / file[1]).write_text(block[file.end():], encoding="utf-8")
        elif kind == "text" and (ran := re.match(r"\$ gijk run (\w+)\.gijk\n", block)):
            names.append((ran[1], block[ran.end():]))
    return [(folder, n, out) for n, out in names]

def guide_block(folder, name, want):
    """Some blocks show an error of the compiler, so the whole screen counts."""
    ran = subprocess.run([GIJK, "run", f"--cc={CC}", f"{name}.gijk"], cwd=folder, capture_output=True)
    got = text(ran.stdout) + text(ran.stderr)
    return [] if got.strip() == want.strip() else [f"first-hour.md, {name}.gijk\n--- got ---\n{got}\n--- the guide says ---\n{want}\n-----------"]

def main():
    if shutil.which(CC) is None: sys.exit(f"{CC} is not installed")
    flag = standard()
    with tempfile.TemporaryDirectory() as t:
        temp = pathlib.Path(t)
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
            folder = HERE / "run"
            jobs = [pool.submit(check, folder, p.stem, expected(folder, p.stem), temp, flag) for p in sorted(folder.glob("*.gijk")) if ONLY in p.stem]
            programs = len(jobs)
            jobs += [pool.submit(guide_block, *g) for g in guide_programs(temp) if ONLY in g[1]]
            problems = [p for j in jobs for p in j.result()]
    for p in problems: print(p)
    print(f"{programs} programs and {len(jobs) - programs} blocks of the guide with {CC}, {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
