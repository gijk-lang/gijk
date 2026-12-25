#!/usr/bin/env python3
"""Checks that gijkc and tools/gijk_parse.py accept and reject the same programs.
Usage: compare_parsers.py path/to/syntax_check [number of changed programs] [seed]

It reads tests/syntax/accept and tests/syntax/reject, and then random
programs: accepted ones with small changes, and short lines of random words."""
import importlib.util, pathlib, random, re, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("gijk_parse", HERE.parent / "tools" / "gijk_parse.py")
oracle = importlib.util.module_from_spec(spec)
spec.loader.exec_module(oracle)

PIECE = re.compile(r'\n *|//[^\n]*|r?"(?:\\.|[^"\\\n])*"|\w+|\.\{|\?\?|\.\.|->|[^\w\s]| +')
EXTRA = ["(", ")", "[", "]", "{", "}", ".{", ":", ",", ".", "..", "->", "??", "|", "<", " < ", ">", " > ", " + ", "-", "!",
         "?", "=", " = ", ";", "@", " ", "\n", "\n    ", "\n        ", "a", "A", "1", '"x"', '"{a}"', " and ", " not ",
         " if ", " else ", " for ", " in ", " match ", " return ", " let ", " fn ", " view ", " catch ", " using ",
         " with ", " from ", " pub ", " none ", " struct ", " try ", " comptime ", "()", "[]", "<T>"]

VALUE = ["a", "b", "A", "x", "1", '"t"', "none", "f(a)", "[1]", "(a)", ".{ a: 1 }", "|p| ", "|| "]
BETWEEN = [" + ", " - ", "-", " < ", " > ", "<", ">", " == ", " and ", " or ", "..", " .. ", " >> ", " << ", " | ", " & ",
           " ?? ", " ?? return ", " ?? break ", " using ", " catch ", " catch |e| ", ".", "[", "]", "(", ")", ", ", " = ",
           " += ", " >>= ", " != ", ": ", "<T>", " ", "not ", "try ", "view ", "~", "-", "!", "?", "|", "&", ";"]
FRAME = ["fn f():\n    @\n", "fn f():\n    let a = @\n", "fn f():\n    if @:\n        x\n", "fn f():\n    xs[@]\n",
         "fn f():\n    match x:\n        @ -> 1\n", "fn f(a: @):\n    x\n", "let a: @ = 1\n", "enum E:\n    @\n",
         "struct S:\n    a: @\n", "fn f():\n    return @\n", "fn f<@>():\n    x\n", "fn f() { @ }\n", 'fn f():\n    "{@}"\n',
         "fn f() -> @:\n    x\n", "extern @:\n    fn f()\n", "@a(@)\nfn f():\n    x\n", "fn f():\n    for @ in x:\n        y\n"]
TYPE = ["i32", "T", "view ", "inout ", "?", "[", "]", "[T]", "[T; 4]", "(", ")", ", ", " ! ", "fn(", ") -> ", "any ", "List<", ">",
        "<", " with ", " from ", "a", ".", ": ", " + ", "comptime ", "4", "; ", " "]

def random_line(rng):
    """A short random value, type or pattern inside a small program."""
    frame, words = rng.choice(FRAME), []
    if rng.random() < 0.3: words = [rng.choice(TYPE) for _ in range(rng.randrange(1, 6))]
    else:
        for _ in range(rng.randrange(1, 4)): words += [rng.choice(VALUE), rng.choice(BETWEEN)]
        if rng.random() < 0.8: words.append(rng.choice(VALUE))
    at = frame.rindex("@")
    return frame[:at] + "".join(words) + frame[at + 1:]

def by_oracle(path):
    try:
        oracle.parse(path.read_text(encoding="utf-8-sig"))
        return "accept"
    except (oracle.Err, ValueError, IndexError, RecursionError):
        return "reject"

def by_gijkc(program, paths):
    out = []
    for i in range(0, len(paths), 200):
        done = subprocess.run([program, *map(str, paths[i:i + 200])], capture_output=True, text=True, encoding="utf-8")
        if done.returncode != 0: sys.exit(f"syntax_check failed: {done.stdout[-500:]}{done.stderr[-2000:]}")
        out += [line.split(" ", 1)[0] for line in done.stdout.splitlines()]
    return out

def change(rng, text, other):
    parts = PIECE.findall(text)
    start = rng.randrange(len(parts))             # a short part of the file keeps the programs small
    for _ in range(rng.choice([1, 1, 1, 2, 3])):
        i = min(len(parts) - 1, start + rng.randrange(12))
        kind = rng.randrange(5)
        if kind == 0: del parts[i]
        elif kind == 1: parts.insert(i, rng.choice(EXTRA))
        elif kind == 2: parts[i] = rng.choice(EXTRA)
        elif kind == 3: parts.insert(i, parts[rng.randrange(len(parts))])
        else: parts[i] = rng.choice(PIECE.findall(other))
        if not parts: return "\n"
    return "".join(parts)

def main():
    program, count = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0
    rng = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
    problems = []
    files = sorted((HERE / "syntax").glob("*/*.gijk"))
    for path, got in zip(files, by_gijkc(program, files), strict=True):
        want = path.parent.name
        if got != want: problems.append(f"{path}: gijkc says {got}")
        if by_oracle(path) != want: problems.append(f"{path}: gijk_parse.py says {by_oracle(path)}")

    texts = [p.read_text(encoding="utf-8") for p in files if p.parent.name == "accept"]
    accepted, different = 0, []
    with tempfile.TemporaryDirectory() as folder:
        paths = []
        for i in range(count):
            paths.append(pathlib.Path(folder) / f"{i}.gijk")
            text = random_line(rng) if i % 2 else change(rng, rng.choice(texts), rng.choice(texts))
            paths[-1].write_text(text, encoding="utf-8", newline="\n")
        for path, got in zip(paths, by_gijkc(program, paths), strict=True):
            want = by_oracle(path)
            accepted += got == "accept"
            if got != want: different.append((path.read_text(encoding="utf-8"), got, want))
    for text, got, want in sorted(different, key=lambda d: len(d[0]))[:5]:
        problems.append(f"gijkc: {got}, gijk_parse.py: {want}\n---\n{text}\n---")
    print(*problems, sep="\n")
    print(f"{len(files)} files and {count} changed programs ({accepted} of them valid), "
          f"{len(different)} disagreements, {len(problems)} problems")
    sys.exit(bool(problems))

main()
