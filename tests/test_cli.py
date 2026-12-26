#!/usr/bin/env python3
"""Runs the gijk command on real files. Usage: test_cli.py path/to/gijk"""
import json, pathlib, re, shutil, subprocess, sys, tempfile

GIJK = pathlib.Path(sys.argv[1]).resolve()
failures = 0

def run(folder, *args):
    r = subprocess.run([GIJK, *args], cwd=folder, capture_output=True, text=True, encoding="utf-8")
    return r.returncode, r.stdout, r.stderr

def check(name, got, want):
    global failures
    if got == want: return
    failures += 1
    print(f"{name}:\n--- got ---\n{got}\n--- want ---\n{want}\n-----------")

def main():
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        ugly, neat = b"fn f() { g( 1,2 ) }\n", b"fn f():\n    g(1, 2)\n"
        (folder / "sub").mkdir()
        (folder / ".hidden").mkdir()
        a, b = folder / "a.gijk", folder / "sub" / "b.gijk"
        a.write_bytes(neat)
        b.write_bytes(ugly)
        (folder / ".hidden" / "c.gijk").write_bytes(ugly)
        (folder / "notes.txt").write_bytes(ugly)

        check("--check finds the file", run(folder, "fmt", "--check"),
              (1, "would change sub/b.gijk\n2 files checked, 1 would change\n", ""))
        check("--check changes nothing", b.read_bytes(), ugly)
        check("fmt changes it", run(folder, "fmt"), (0, "changed sub/b.gijk\n2 files checked, 1 changed\n", ""))
        check("the new text", b.read_bytes(), neat)
        check("nothing is left over", sorted(p.name for p in b.parent.iterdir()), ["b.gijk"])
        check("fmt again", run(folder, "fmt"), (0, "2 files checked, 0 changed\n", ""))
        check("--check is content", run(folder, "fmt", "--check", "a.gijk"), (0, "1 file checked, 0 would change\n", ""))
        check("hidden folders are left alone", (folder / ".hidden" / "c.gijk").read_bytes(), ugly)
        check("other files are left alone", (folder / "notes.txt").read_bytes(), ugly)

        broken = b"fn f() { g( }\n"
        a.write_bytes(broken)
        b.write_bytes(ugly)
        code, out, err = run(folder, "fmt")
        check("a broken file", (code, out, "a.gijk:1:" in err), (1, "changed sub/b.gijk\n2 files checked, 1 changed\n", True))
        check("a broken file stays", a.read_bytes(), broken)

        code, out, err = run(folder, "fmt", "nope.gijk")
        check("a missing file", (code, err.splitlines()[:2]),
              (1, ["error[E0904]: `nope.gijk` cannot be read", "  --> command line:1:10"]))
        code, out, err = run(folder, "fmt", "--chek")
        check("a wrong option", (code, out, err.splitlines()[0]), (2, "", "error[E0903]: `gijk fmt` has no option `--chek`"))
        code, out, err = run(folder, "format")
        check("a wrong command", (code, out, err.splitlines()[0]), (2, "", "error[E0902]: `format` is not a gijk command"))
        good = folder / "good.gijk"
        good.write_text('pub fn main() -> void ! Error:\n    print("made")\n    return Error.{ message: "and failed" }\n')
        check("run gives the exit code on", run(folder, "run", "good.gijk"), (1, "made\n", "error: and failed\n"))
        check("build is quiet", run(folder, "build", "-o", "app", "good.gijk"), (0, "", ""))
        made = subprocess.run([folder / ("app.exe" if sys.platform == "win32" else "app")], capture_output=True, text=True)
        check("the program runs alone", (made.returncode, made.stdout), (1, "made\n"))
        check("--emit-c", run(folder, "build", "--emit-c", "good.gijk"), (0, "", ""))
        # A library for C
        (folder / "tool.gijk").write_text("@export_c\npub fn one() -> i64:\n    return 1\n")
        check("--lib --emit-c", run(folder, "build", "--lib", "--emit-c", "tool.gijk"), (0, "made tool.h, tool.c, gijk_rt.h\n", ""))
        check("again", run(folder, "build", "--lib", "--emit-c", "tool.gijk"), (0, "made tool.h, tool.c, gijk_rt.h\n", ""))
        (folder / "tool.c").write_text("int main(void) { return 0; }\n")
        for lib in (["--lib"], ["--lib", "--emit-c"]):
            code, out, err = run(folder, "build", *lib, "tool.gijk")
            check("a file of the user", (code, out, err.splitlines()[0]), (1, "", "error[E0915]: `tool.c` is there already, and gijk did not make it"))
        check("it stays", (folder / "tool.c").read_text(), "int main(void) { return 0; }\n")
        code, out, err = run(folder, "build", "--lib", "good.gijk")
        check("nothing for C", (code, out, err.splitlines()[0]), (1, "", "error[E0913]: `good.gijk` has no function for C, so a library would be empty"))
        code, out, err = run(folder, "run", "--lib", "good.gijk")
        check("run has no --lib", (code, err.splitlines()[0]), (2, "error[E0903]: `gijk run` has no option `--lib`"))
        check("the C files", ((folder / "good.c").exists(), (folder / "gijk_rt.h").exists()), (True, True))
        (folder / "alone.gijk").write_text("fn f(xs: inout List<String>, r: inout Region):\n    xs.append(\"a\")\n    let s = \"a{1}\" using r\n    print(s)\n\npub fn main():\n"
                                           "    region r:\n        var xs = List<String>.new() using r\n        f(inout xs, inout r)\n")
        check("a program with a lent region", run(folder, "build", "--emit-c", "alone.gijk"), (0, "", ""))
        c = (folder / "alone.c").read_text()
        check("only xs is restrict", ("*restrict xs" in c, "GijkRegion *r" in c, "GijkRegion *restrict" in c), (True, True, False))
        (folder / "deep.gijk").write_text("fn f(n: i64) -> i64:\n    return 1 + f(n + 1)\n\npub fn main():\n    print(\"{f(0)}\")\n")
        code, out, err = run(folder, "run", "deep.gijk")
        check("a full stack", (code, out, err.splitlines()[:1]),
              (101, "", ["stopped: the program ran out of stack, because functions call each other too many times"]))
        if shutil.which("clang") and sys.platform != "win32": check("its place", err.splitlines()[1:], ["  --> deep.gijk:1"])

        code, out, err = run(folder, "run", "--cc=no-such-compiler", "good.gijk")
        check("no C compiler", (code, out, err.splitlines()[0]), (1, "", "error[E0908]: no C compiler that knows C23 was found"))
        if sys.platform != "win32": # made-up compilers: one is too old, and one has no C library
            for name, script, want in [("old", '[ "$1" = --version ]', "is too old"), ("bare", 'case "$*" in *plain.c|--version) exit 0;; esac; exit 1', "does not find `stdio.h`")]:
                fake = folder / name
                fake.write_text("#!/bin/sh\n" + script + "\n")
                fake.chmod(0o755)
                code, out, err = run(folder, "run", f"--cc={fake}", "good.gijk")
                check(name + " C compiler", (code, out, want in err.splitlines()[0], "= help: install " in err), (1, "", True, True))
        code, out, err = run(folder, "--version")
        check("--version", (code, re.fullmatch(r"gijk \d+\.\d+\.\d+(-dev)?\n", out) is not None, err), (0, True, ""))
        code, out, err = run(folder, "build", "good.gijk", "-o")
        check("-o without a name", (code, out, err.splitlines()[0]), (2, "", "error[E0910]: `-o` needs a name after it"))
        code, out, err = run(folder, "run", "a.gijk")
        check("run shows mistakes", (code, out, "a.gijk:1:" in err), (1, "", True))

        # gijk check --json and gijk fix
        moved = "fn eat(s: String):\n    print(s)\n\npub fn main():\n    let s = \"a{1}\"\n    eat(s)\n    print(s)\n"
        wrong = folder / "wrong.gijk"
        wrong.write_text(moved, newline="\n")
        code, out, err = run(folder, "check", "--json", "wrong.gijk")
        shown = json.loads(out)
        first = shown["diagnostics"][0]
        check("--json", (code, err, shown["errors"], first["code"], first["span"]["file"], first["span"]["start"]["line"]),
              (1, "", 1, "E0310", "wrong.gijk", 7))
        check("--json has the fix", [f["replacement"] for f in first["fixes"]], [".copy()"])
        check("--json has a help line", first["help"] != "", True)
        check("--json without mistakes", run(folder, "check", "--json", "good.gijk"), (0, '{"diagnostics":[],"errors":0,"warnings":0}\n', ""))
        code, out, err = run(folder, "check", "--json", "nope.gijk")
        check("--json for a missing file", (code, json.loads(out)["diagnostics"][0]["code"], err), (1, "E0904", ""))
        check("fix", run(folder, "fix", "wrong.gijk"), (0, "wrong.gijk:6\n-     eat(s)\n+     eat(s.copy())\n", ""))
        check("the fixed file", wrong.read_text(), moved.replace("eat(s)\n    print", "eat(s.copy())\n    print"))
        check("it runs", run(folder, "run", "wrong.gijk"), (0, "a1\na1\n", ""))
        check("nothing to fix", run(folder, "fix", "wrong.gijk"), (0, "wrong.gijk has nothing to fix\n", ""))
        wrong.write_text(moved + "    print(nope)\n", newline="\n")
        code, out, err = run(folder, "fix", "wrong.gijk")
        check("a mistake that needs a person", (code, out, "error[E0201]" in err, "error[E0912]" in err), (1, "", True, True))
        check("it changed nothing", wrong.read_text(), moved + "    print(nope)\n")
        check("fix without a file", run(folder, "fix")[0], 2)

        check("help", run(folder, "--help")[0::2], (0, ""))
        check("no command", run(folder)[0::2], (2, ""))
    print("all checks passed" if failures == 0 else f"{failures} checks failed")
    sys.exit(failures != 0)

main()
