#!/usr/bin/env python3
"""The script of the beginner test: a program that does the task passes, others do not, and the record holds nothing personal.
Usage: test_beginner.py path/to/gijk"""
import os, pathlib, re, subprocess, sys, tempfile

GIJK = str(pathlib.Path(sys.argv[1]).resolve())
ROOT = pathlib.Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "beginner-test" / "test.py"
GOOD = (ROOT / "tests" / "input" / "expenses.gijk").read_text(encoding="utf-8")
problems = []

def expect(what, result, code, *words):
    text = result.stdout + result.stderr
    if result.returncode != code or any(w not in text for w in words): problems.append(f"{what}: exit code {result.returncode}\n{text}")

with tempfile.TemporaryDirectory() as folder:
    program = pathlib.Path(folder, "expenses.gijk")
    def run(*args):
        return subprocess.run([sys.executable, str(SCRIPT), *args], cwd=folder, capture_output=True, encoding="utf-8", env={**os.environ, "GIJK": GIJK, "PYTHONIOENCODING": "utf-8"})
    expect("a check before the start", run("check", "1"), 1, "test.py start")
    expect("start", run("start"), 0, "The clock is running")
    expect("a second start", run("start"), 1, "running already")
    page = (ROOT / "beginner-test" / "TASK.md").read_text(encoding="utf-8")
    if pathlib.Path(folder, "expenses.txt").read_text(encoding="utf-8") not in page: problems.append("expenses.txt is not the one of the page")
    expect("no program", run("check", "1"), 1, "There is no expenses.gijk")
    program.write_text("pub fn main():\n    print(prize)\n", encoding="utf-8")
    expect("a program with a mistake", run("check", "1"), 1, "E0202", "Not yet")
    program.write_text('pub fn main():\n    print("5 lines")\n', encoding="utf-8")
    expect("a program that does not read the file", run("check", "1"), 1, "Expected:\n7 lines", "Your program showed:\n5 lines")
    program.write_text(GOOD.replace("kinds.sort()", ""), encoding="utf-8")
    expect("part 2 without sorting", run("check", "2"), 0, "Part 2 works")
    expect("part 3 without sorting", run("check", "3"), 1, "Not yet")
    program.write_text(GOOD, encoding="utf-8")
    for part in "1234": expect(f"part {part}", run("check", part), 0, f"Part {part} works")
    expect("stuck", run("stuck", "what is a view?"), 0, "Noted")
    result = run("finish")
    expect("finish", result, 0, "finished within one hour: yes", "errors at the checks: E0202 (1)", "what is a view?", "Nothing was sent")
    text = pathlib.Path(folder, "result.txt").read_text(encoding="utf-8")
    form = r"system: \w+|ended after: [\d.]+ minutes|part \d: done after [\d.]+ minutes, \d+ checks|finished within one hour: yes|errors at the checks: .*|stuck after [\d.]+ minutes: .*"
    problems += [f"a line that nobody expects in result.txt: {line}" for line in text.splitlines() if not re.fullmatch(form, line)]

print("\n".join(problems) if problems else "the beginner test works")
sys.exit(1 if problems else 0)
