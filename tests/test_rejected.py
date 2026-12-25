#!/usr/bin/env python3
"""Programs that gijk must reject, for two very different reasons.

tests/unsound     each one touched freed memory once, because gijk accepted it. It must stay rejected forever.
tests/too_strict  each one is safe, but the rules cannot see it. They are collected here for a later version. When one
                  is accepted, that is good news only if proofs/Model.lean accepts it too. Then it moves to tests/run.

The first line of a file names the error: // E0302: why

Usage: test_rejected.py path/to/gijk
"""
import pathlib, re, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
GIJK = pathlib.Path(sys.argv[1]).resolve()
problems, count = [], 0
for path in sorted([*(HERE / "unsound").glob("*.gijk"), *(HERE / "too_strict").glob("*.gijk")]):
    count += 1
    want = re.match(r"// (E\d{4}): \S", path.read_text(encoding="utf-8"))
    ran = subprocess.run([GIJK, "check", path.name], cwd=path.parent, capture_output=True)
    shown = ran.stderr.decode("utf-8", "replace")
    codes = re.findall(r"^error\[(E\d{4})\]", shown, re.M)
    if not want: problems.append(f"{path}: the first line must look like `// E0302: why`")
    elif ran.returncode != 1 or codes != [want[1]]: problems.append(f"{path}: want only {want[1]}, got {codes}\n{shown}")
for p in problems: print(p)
print(f"{count} programs, {len(problems)} problems")
sys.exit(1 if problems or count == 0 else 0)
