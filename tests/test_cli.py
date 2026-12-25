#!/usr/bin/env python3
"""Runs the gijk command on real files. Usage: test_cli.py path/to/gijk"""
import pathlib, subprocess, sys, tempfile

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
        check("help", run(folder, "--help")[0::2], (0, ""))
        check("no command", run(folder)[0::2], (2, ""))
    print("all checks passed" if failures == 0 else f"{failures} checks failed")
    sys.exit(failures != 0)

main()
