#!/usr/bin/env python3
"""Runs every program in tests/run and the code blocks of README.md, docs/first-hour.md and docs/testing.md.

Usage: test_programs.py path/to/gijk C-COMPILER [part of a name]

Each program runs at -O0 with sanitizers, which also look for leaks on Linux, and at -O3. Both must give what the files next to
it say: name.out is the output, name.err an error that reached main (exit code 1), name.trap a stop (exit code 101).
The C code must compile without warnings.
"""
import concurrent.futures, os, pathlib, re, shutil, subprocess, sys, tempfile

import sanitizer

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
ONLY = sys.argv[3] if len(sys.argv) > 3 else ""
HERE = pathlib.Path(__file__).resolve().parent
WINDOWS = os.name == "nt"
PAGES = [HERE.parent / "README.md", HERE.parent / "docs" / "first-hour.md", HERE.parent / "docs" / "testing.md"]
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

def check(folder, name, want, temp, flag, env):
    """Gives a list of problems."""
    temp = temp / name
    temp.mkdir()
    c = temp / f"{name}.c"
    made = subprocess.run([GIJK, "build", "--emit-c", "-o", c, f"{name}.gijk"], cwd=folder, capture_output=True)
    if made.returncode != 0: return [f"{name}: gijk build failed\n{text(made.stderr)}"]
    problems = []
    for mode, flags in MODES.items():
        exe = temp / f"{name}-{mode[:2]}.exe"
        command = [CC, flag, *WARNINGS, "-ffp-contract=off", *flags, c, "-o", exe] + ([] if WINDOWS else ["-lm"])
        built = subprocess.run(command, capture_output=True)
        if built.returncode != 0:
            problems.append(f"{name}, {mode}: the C code does not compile\n{text(built.stderr)[:3000]}")
            continue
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

def guide_programs(guide, temp):
    """The code blocks of a page. The block after a program with the first line "$ gijk run name" or "$ gijk test name" is what it shows. Typed
    lines are in it too, as on a real screen. A comment before the block says what they are, and may replace a part of the program."""
    folder = temp / guide.stem
    folder.mkdir()
    names, page = [], guide.read_text(encoding="utf-8")
    for found in re.finditer(r"^```(\w*)\n(.*?)^```$", page, re.M | re.S):
        kind, block = found.groups()
        if kind == "gijk":
            name = re.match(r"// (\w+)\.gijk\n", block)
            if not name: sys.exit(guide.name + ": a program needs its file name in the first line:\n" + block)
            (folder / f"{name[1]}.gijk").write_text(block, encoding="utf-8")
        elif kind == "text" and (file := re.match(r"(\w+\.txt):\n", block)):
            (folder / file[1]).write_text(block[file.end():], encoding="utf-8")
        elif kind == "text" and (ran := re.match(r"\$ gijk (run|test) (\w+)\.gijk\n", block)):
            typed, before = [], page[:found.start()].rstrip()
            if before.endswith("-->"):
                comment = re.fullmatch(r"The test types: (.*?)\.(?: It puts (.+) in place of (.+)\.)?", before[before.rindex("<!--") + 4:-3].strip())
                typed = ["" if t == "and an empty line" else t for t in comment[1].split(", ")]
                if comment[2]:
                    program = folder / f"{ran[2]}.gijk"
                    code = program.read_text(encoding="utf-8")
                    if code.count(comment[3]) != 1: sys.exit(f"{guide.name}: {comment[3]} must be in {ran[2]}.gijk once")
                    program.write_text(code.replace(comment[3], comment[2]), encoding="utf-8")
            names.append((ran[2], block[ran.end():], typed, ran[1]))
    return [(folder, n, out, guide.name, typed, command) for n, out, typed, command in names]

def guide_block(folder, name, want, page, typed, command):
    """Some blocks show an error of the compiler, so the whole screen counts."""
    ran = subprocess.run([GIJK, command, f"--cc={CC}", f"{name}.gijk"], cwd=folder, capture_output=True, input="".join(t + "\n" for t in typed).encode())
    got = text(ran.stdout) + text(ran.stderr)
    at = 0
    for t in typed: # a pipe does not show what somebody types
        at = re.compile("(?<=[:>] )" + re.escape(t) + "\n").search(want, at).start()
        want = want[:at] + want[at + len(t) + 1:]
    return [] if got.strip() == want.strip() else [f"{page}, {name}.gijk\n--- got ---\n{got}\n--- the page says ---\n{want}\n-----------"]

def main():
    if shutil.which(CC) is None: sys.exit(f"{CC} is not installed")
    flag, env = standard(), sanitizer.environment(CC)
    with tempfile.TemporaryDirectory() as t:
        temp = pathlib.Path(t)
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
            folder = HERE / "run"
            jobs = [pool.submit(check, folder, p.stem, expected(folder, p.stem), temp, flag, env) for p in sorted(folder.glob("*.gijk")) if ONLY in p.stem]
            programs = len(jobs)
            jobs += [pool.submit(guide_block, *g) for page in PAGES for g in guide_programs(page, temp) if ONLY in g[1]]
            problems = [p for j in jobs for p in j.result()]
    for p in problems: print(p)
    print(f"{programs} programs and {len(jobs) - programs} blocks of the pages with {CC}, {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
