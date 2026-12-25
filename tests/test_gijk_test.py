#!/usr/bin/env python3
"""`gijk test`, and the tests of the standard library, which are Gijk tests. Usage: test_gijk_test.py path/to/gijk C-COMPILER"""
import concurrent.futures, os, pathlib, re, subprocess, sys, tempfile

import sanitizer

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
STD = pathlib.Path(__file__).resolve().parent / "std"
WINDOWS = os.name == "nt"
problems = []

def check(name, got, want):
    if got != want: problems.append(f"{name}:\n--- got ---\n{got}\n--- want ---\n{want}\n-----------")

def test(folder, *words, command="test"):
    r = subprocess.run([GIJK, command, f"--cc={CC}", *words], cwd=folder, capture_output=True, encoding="utf-8", timeout=300, env=sanitizer.environment(CC))
    return r.returncode, r.stdout, r.stderr

SHOP = '''import std.io
import std.process
import std.test
import tools.words

enum Color:
    Red
    Blue

fn total(prices: view [f64]) -> f64:
    var sum = 0.0
    for p in prices:
        sum += p
    return sum

@test
fn good_checks():
    test.near(total([0.1, 0.2]), 0.3, 0.000001)
    test.near(got = 1.5, distance = 0.6, want = 2.0)
    let small: u8 = 7
    test.equal(small, 7)
    test.equal(7, small)
    test.equal(Color.Red, Color.Red)
    test.equal(true, 1 < 2)
    test.equal("a".copy(), "a")
    test.equal("a", "a".copy())
    test.equal(process.args().len, 0)

@test
fn bad_floats():
    test.equal(total([0.1, 0.2]), 0.3)

@test
fn bad_near():
    test.near(total([0.1, 0.2]), 0.4, 0.01)

@test
fn bad_text():
    print("printed before")
    test.equal(words.both("Zoë", "Ali"), "Zoë \\"and\\" Ali\\n")

@test
fn bad_enum():
    test.equal(Color.Red, Color.Blue)

@test
fn bad_truth():
    let xs = [1, 2]
    test.is_true(xs.len == 3 or
        xs[0] == 2)

@test
fn bad_index():
    let xs = [1, 2]
    let n = xs.len
    print("{xs[n]}")

@test
fn bad_input() -> void ! Error:
    let answer = try io.ask("Name? ")
    print("{answer}")

fn forever(n: i64) -> i64:
    return forever(n + 1) + n

@test
fn bad_recursion():
    test.equal(forever(1), 1)

pub fn main():
    print("{total([1.0])}")
'''
SAYS = '''shop.gijk: 1 of 9 passed
  FAILED bad_floats
    stopped: the values are not equal
      got:      0.30000000000000004
      expected: 0.3
      --> shop.gijk:31
  FAILED bad_near
    stopped: the numbers are too far apart
      got:      0.30000000000000004
      expected: 0.4, at most 0.01 away
      --> shop.gijk:35
  FAILED bad_text
    printed before
    stopped: the texts are not equal
      got:      "Zoë and Ali"
      expected: "Zoë \\"and\\" Ali\\n"
      --> shop.gijk:40
  FAILED bad_enum
    stopped: the values are not equal
      got:      Color.Red
      expected: Color.Blue
      --> shop.gijk:44
  FAILED bad_truth
    stopped: this is not true: xs.len == 3 or xs[0] == 2
      --> shop.gijk:49
  FAILED bad_index
    stopped: the index is 2, but there are only 2 items
      --> shop.gijk:56
  FAILED bad_input
    Name? error: the input has ended
  FAILED bad_recursion
    stopped: RECURSION
      --> shop.gijk:63
tools/words.gijk: 2 passed

3 passed, 8 failed
'''
WORDS = '''import std.test
import tools.more

pub fn both(a: str, b: str) -> String:
    return "{a} and {b}{more.nothing()}"

@test
fn both_words():
    test.equal(both("a", "b"), "a and b")

@test
pub fn both_empty() -> void ! Error:
    test.equal(both("", ""), " and ")
'''

def commands(folder):
    (folder / "tools").mkdir()
    (folder / ".hidden").mkdir()
    files = {"shop.gijk": SHOP, "tools/words.gijk": WORDS, "tools/more.gijk": 'pub fn nothing() -> str:\n    return ""\n',
             ".hidden/no.gijk": "@test\nfn broken(", "notes.gijk": "// @test is only in a comment here\nfn f():\n    return\n"}
    for name, text in files.items(): (folder / name).write_text(text, encoding="utf-8")

    code, out, err = test(folder)
    out = re.sub(r"(FAILED bad_recursion\n    stopped: ).*", r"\1RECURSION", out)
    says = SAYS.replace("RECURSION\n      --> shop.gijk:63\n", "RECURSION\n") if WINDOWS else SAYS # Windows does not know the place of a full stack
    check("everything", (code, out, err), (1, says, ""))
    check("a folder", test(folder, "tools"), (0, "tools/words.gijk: 2 passed\n\n2 passed, 0 failed\n", ""))
    check("a file", test(folder, "tools/words.gijk"), (0, "tools/words.gijk: 2 passed\n\n2 passed, 0 failed\n", ""))
    check("a file twice", test(folder, "tools/words.gijk", "./tools"), (0, "tools/words.gijk: 2 passed\n\n2 passed, 0 failed\n", ""))
    check("a name", test(folder, "both_w"), (0, "tools/words.gijk: 1 passed\n\n1 passed, 0 failed\n", ""))
    check("two names", test(folder, "both_w", "good"), (0, "shop.gijk: 1 passed\ntools/words.gijk: 1 passed\n\n2 passed, 0 failed\n", ""))
    check("a folder and a name", test(folder, "tools", "empty"), (0, "tools/words.gijk: 1 passed\n\n1 passed, 0 failed\n", ""))
    check("the whole path", test(folder / "tools", str(folder), "both")[:2], (0, f"{folder.as_posix()}/tools/words.gijk: 2 passed\n\n2 passed, 0 failed\n"))
    code, out, err = test(folder, "nope")
    check("no tests", (code, out, err.splitlines()[0]), (1, "", "error[E0916]: no tests were found in this folder with the name `nope`"))
    for word in ("no.gijk", "no/folder"):
        code, out, err = test(folder, word)
        check(f"missing {word}", (code, out, err.splitlines()[0]), (2, "", f"error[E0904]: `{word}` cannot be read"))
    code, out, err = test(folder, "--slowly")
    check("a wrong option", (code, out, err.splitlines()[0]), (2, "", "error[E0903]: `gijk test` has no option `--slowly`"))

    # Normal programs work, and have no trace of the tests.
    check("run", test(folder, "shop.gijk", command="run"), (0, "1.0\n", ""))
    check("build", test(folder, "--emit-c", "-o", "out", "shop.gijk", command="build"), (0, "", ""))
    c = (folder / "out.c").read_text(encoding="utf-8")
    check("the C code", [w for w in ("both", "good_checks", "forever", "gijk_check", "Color") if w in c], [])

    (folder / "broken.gijk").write_text("@test\nfn t(x: i64):\n    return\n")
    code, out, err = test(folder, "tools", "broken.gijk")
    check("a file with a mistake", (code, out, err.splitlines()[0]),
          (1, "tools/words.gijk: 2 passed\n\n2 passed, 0 failed, 1 file has mistakes\n", "error[E0344]: the test `t` must take nothing and give nothing back"))

    # More tests than the machine has cores, and one that prints a lot.
    many = "".join(f"@test\nfn t{i}():\n    test.equal({i} % 50, {i} - {i // 50 * 50 if i != 77 else 1})\n\n" for i in range(150))
    (folder / "many.gijk").write_text("import std.test\n\n" + many + '@test\nfn prints():\n    for i in 0..20000:\n        print("line {i}")\n    test.is_true(false)\n')
    code, out, err = test(folder, "many.gijk")
    lines = out.splitlines()
    check("many tests", (code, lines[0], lines[1], lines[-1], err), (1, "many.gijk: 149 of 151 passed", "  FAILED t77", "149 passed, 2 failed", ""))
    check("a long output", ("... (only the end is shown)" in out, "line 19999" in out, "line 100\n" in out, len(out) < 40000), (True, True, False, True))

def library(options):
    # Each run in a folder of its own, because some tests write files.
    with tempfile.TemporaryDirectory() as t:
        code, out, err = test(t, *options, str(STD))
        name = " ".join(options)
        if code != 0 or not re.search(r"\n\n\d+ passed, 0 failed\n$", out): problems.append(f"the tests of std with {name}:\n{out}{err}")
        check(f"files left over with {name}", os.listdir(t), [])
        return out.splitlines()[-1]

def main():
    with tempfile.TemporaryDirectory() as t, concurrent.futures.ThreadPoolExecutor(3) as pool:
        first = pool.submit(commands, pathlib.Path(t).resolve())
        runs = [pool.submit(library, o) for o in (["-O3"], ["-O0", "--sanitize"])]
        first.result()
        print("std:", *{r.result() for r in runs})
    for p in problems: print(p)
    print(f"{len(problems)} problems")
    return 1 if problems else 0

if __name__ == "__main__": sys.exit(main())
