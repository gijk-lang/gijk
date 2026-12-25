#!/usr/bin/env python3
"""Makes the library tests/library/shop.gijk and uses it from C and C++, and follows docs/c-library.md.

Usage: test_library.py path/to/gijk C-COMPILER C++-COMPILER

host.c is built as C99 and as C++, with the static and with the shared library, with and without sanitizers. host.out is what it
shows. With the name of a rule, it breaks that rule and must stop with the message in host.stops.
"""
import concurrent.futures, os, pathlib, re, shutil, subprocess, sys, tempfile

import sanitizer

GIJK, CC, CXX = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2], sys.argv[3]
HERE = pathlib.Path(__file__).resolve().parent
FILES = HERE / "library"
WINDOWS, MAC = os.name == "nt", sys.platform == "darwin"
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-g"]
STRICT = ["-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Wconversion"]
LANGUAGES = {"C99": [CC, "-x", "c", "-std=c99", "-Wstrict-prototypes"], "C++": [CXX, "-x", "c++", "-std=c++11"]}

def text(data): return data.decode("utf-8", "replace").replace("\r\n", "\n")

def run(command, cwd=None, env=None):
    ran = subprocess.run([str(c) for c in command], cwd=cwd, env=env, capture_output=True, timeout=120)
    return ran.returncode, text(ran.stdout), text(ran.stderr)

def must(command, cwd=None):
    code, out, err = run(command, cwd)
    if code != 0: sys.exit(f"{' '.join(map(str, command))} failed\n{out}{err}")
    return out

def names(name):
    if WINDOWS: return f"{name}.lib", f"{name}.dll"
    return f"lib{name}.a", f"lib{name}.dylib" if MAC else f"lib{name}.so"

def link(folder, name, shared):
    """The words after the source files that add the library."""
    if WINDOWS: return [folder / (f"{name}.dll.lib" if shared else f"{name}.lib")]
    if shared: return [f"-L{folder}", f"-l{name}", f"-Wl,-rpath,{folder}"]
    return [folder / f"lib{name}.a", "-lm"]

def stops():
    out = {}
    for line in (FILES / "host.stops").read_text(encoding="utf-8").splitlines():
        rule, want = line.split(": ", 1)
        out[rule] = want
    return out

def host(folder, language, shared, sanitized, env):
    """Gives a list of problems."""
    kind = f"{language}, {'shared' if shared else 'static'}{', sanitized' if sanitized else ''}"
    exe = folder / (re.sub(r"\W+", "_", kind) + ".exe")
    code, out, err = run([*LANGUAGES[language], *STRICT, *(SANITIZE if sanitized else []), f"-I{folder}", FILES / "host.c", "-x", "none", "-Wno-unused-command-line-argument",
                          *link(folder, "shop", shared), "-o", exe])
    if code != 0: return [f"{kind}: host.c does not compile\n{out}{err}"[:3000]]
    problems = []
    got, want = run([exe], env=env), (0, (FILES / "host.out").read_text(encoding="utf-8"), "")
    if got != want: problems.append(f"{kind}: wrong result\n--- got ---\n{got[1]}{got[2]}exit code {got[0]}\n-----------")
    for rule, message in stops().items():
        code, out, err = run([exe, rule], env=env)
        if code != 101 or (out + err).strip().replace("\n  --> ", " --> ") != message:
            problems.append(f"{kind}, {rule}: exit code {code}\n--- got ---\n{out}{err}\n--- want ---\n{message}\n-----------")
    return problems

def exported(folder):
    """A library must not take names that it does not offer."""
    if WINDOWS or shutil.which("nm") is None: return []
    header = (folder / "shop.h").read_text(encoding="utf-8")
    offered = set(re.findall(r"^[a-zA-Z].*?\b(\w+)\(.*\);$", header, re.M))
    seen = set()
    for line in must(["nm", "-g" if MAC else "-D", folder / names("shop")[1]]).splitlines():
        words = line.split()
        if len(words) >= 3 and words[-2] in "TWVDBR": seen.add(words[-1].removeprefix("_") if MAC else words[-1])
    seen -= {"_init", "_fini", "gijk_trap_hook"}
    return [] if seen == offered else [f"the shared library offers {sorted(seen)}\nbut the header {sorted(offered)}"]

def guide(temp):
    """The files, the commands and the output of docs/c-library.md."""
    if WINDOWS or MAC: return [] # it shows the commands for Linux
    folder = temp / "guide"
    folder.mkdir()
    page = (HERE.parent / "docs" / "c-library.md").read_text(encoding="utf-8")
    env = dict(os.environ, PATH=os.pathsep.join([str(GIJK.parent), os.environ["PATH"]]))
    problems = []
    for block in re.findall(r"^```\w*\n(.*?)^```$", page, re.M | re.S):
        if name := re.match(r"// ([\w-]+\.(?:gijk|c|cpp))\n", block):
            (folder / name[1]).write_text(block, encoding="utf-8")
        elif block.startswith("$ "):
            for step in re.split(r"^\$ ", block, flags=re.M)[1:]:
                command, want = step.split("\n", 1)
                ran = subprocess.run(command, shell=True, cwd=folder, env=env, capture_output=True, timeout=120)
                got = text(ran.stdout) + text(ran.stderr)
                if got.strip() != want.strip(): problems.append(f"c-library.md, {command}\n--- got ---\n{got}\n--- the page says ---\n{want}\n-----------")
    return problems

def main():
    env = sanitizer.environment(CC)
    with tempfile.TemporaryDirectory() as t:
        temp = pathlib.Path(t).resolve()
        jobs, problems = [], []
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
            for sanitized in (False, True):
                folder = temp / ("sanitized" if sanitized else "plain")
                folder.mkdir()
                made = must([GIJK, "build", "--lib", f"--cc={CC}", "-o", folder / "shop", *(["--sanitize"] if sanitized else []), "shop.gijk"], FILES)
                missing = [n for n in ["shop.h", "shop.c", "gijk_rt.h", *names("shop")] if n not in made or not (folder / n).exists()]
                if missing: problems.append(f"gijk build --lib did not make {missing}, it said {made}")
                for language in LANGUAGES:
                    for shared in (False, True): jobs.append(pool.submit(host, folder, language, shared, sanitized, env))
            jobs += [pool.submit(exported, temp / "plain"), pool.submit(guide, temp)]
            problems += [p for j in jobs for p in j.result()]
    for p in problems: print(p)
    print(f"8 programs in C and C++ that use a library, {len(stops())} broken rules for each, with {CC}: {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
