#!/usr/bin/env python3
"""Runs the gijk command on real files. Usage: test_cli.py path/to/gijk"""
import pathlib, shutil, subprocess, sys, tempfile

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
        check("the C files", ((folder / "good.c").exists(), (folder / "gijk_rt.h").exists()), (True, True))
        (folder / "deep.gijk").write_text("fn f(n: i64) -> i64:\n    return 1 + f(n + 1)\n\npub fn main():\n    print(\"{f(0)}\")\n")
        code, out, err = run(folder, "run", "deep.gijk")
        check("a full stack", (code, out, err.splitlines()[:1]),
              (101, "", ["stopped: the program ran out of stack, because functions call each other too many times"]))
        if shutil.which("clang") and sys.platform != "win32": check("its place", err.splitlines()[1:], ["  --> deep.gijk:1"])

        code, out, err = run(folder, "run", "--cc=no-such-compiler", "good.gijk")
        check("no C compiler", (code, out, err.splitlines()[0]), (1, "", "error[E0908]: no C compiler that knows C23 was found"))
        code, out, err = run(folder, "build", "good.gijk", "-o")
        check("-o without a name", (code, out, err.splitlines()[0]), (2, "", "error[E0910]: `-o` needs a name after it"))
        code, out, err = run(folder, "run", "a.gijk")
        check("run shows mistakes", (code, out, "a.gijk:1:" in err), (1, "", True))

        check("help", run(folder, "--help")[0::2], (0, ""))
        check("no command", run(folder)[0::2], (2, ""))
    print("all checks passed" if failures == 0 else f"{failures} checks failed")
    sys.exit(failures != 0)

main()
