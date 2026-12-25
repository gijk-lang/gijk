#!/usr/bin/env python3
"""Files, sorting and letters, compared with Python. Usage: test_files.py path/to/gijk C-COMPILER"""
import concurrent.futures, glob, os, pathlib, random, subprocess, sys, tempfile, unicodedata

import sanitizer

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
FILES = pathlib.Path(__file__).resolve().parent / "input"
WINDOWS = os.name == "nt"
problems = []

def check(name, got, want):
    if got != want: problems.append(f"{name}:\n--- got ---\n{got!r}\n--- want ---\n{want!r}\n-----------")

def main():
    env = sanitizer.environment(CC)
    with tempfile.TemporaryDirectory() as t:
        temp = pathlib.Path(t)
        def build(name):
            out = temp / f"{name}.exe"
            made = subprocess.run([GIJK, "build", f"--cc={CC}", "--sanitize", "-o", out, FILES / f"{name}.gijk"], capture_output=True, encoding="utf-8")
            if made.returncode != 0: sys.exit(made.stderr)
            return out
        with concurrent.futures.ThreadPoolExecutor(2) as pool: program, sorting = pool.map(build, ["files", "sorting"])
        folder = temp / "work"
        folder.mkdir()
        def does(*words):
            r = subprocess.run([program, *words], cwd=folder, capture_output=True, env=env, timeout=60)
            if r.returncode != 0: return f"exit code {r.returncode}: {r.stderr.decode('utf-8', 'replace')}"
            return r.stdout.decode()
        error = lambda case, path: f'FileError.{case}(path: "{path}")\n'

        # Files.
        check("missing", does("read", "no.txt"), error("NotFound", "no.txt"))
        check("write", does("write", "é 漢字.txt", "Салом\n"), "")
        check("append", does("append", "é 漢字.txt", "世界"), "")
        check("the bytes", (folder / "é 漢字.txt").read_bytes(), "Салом\n世界".encode())
        check("read", does("read", "é 漢字.txt"), "Салом\n世界\n")
        check("write again", (does("write", "é 漢字.txt", ""), (folder / "é 漢字.txt").read_bytes()), ("", b""))
        check("read an empty file", does("read", "é 漢字.txt"), "\n")
        check("append to nothing", (does("append", "new.txt", "x"), (folder / "new.txt").read_bytes()), ("", b"x"))
        (folder / "bad.txt").write_bytes(b"a\xffb")
        check("not text", does("read", "bad.txt"), error("NotText", "bad.txt"))
        check("write into a missing folder", does("write", "no/a.txt", "x"), error("NotFound", "no/a.txt"))
        check("append into a missing folder", does("append", "no/a.txt", "x"), error("NotFound", "no/a.txt"))
        for op in ("read", "write", "append", "remove", "make", "list"): check(f"{op} without a name", does(op, "", "x"), error("NotFound", ""))
        check("exists", [does("exists", p) for p in ("new.txt", ".", "no", "new.txt/x", "")], ["true\n", "true\n", "false\n", "false\n", "false\n"])

        # Folders.
        check("make folders", (does("make", "a/ü/c"), (folder / "a" / "ü" / "c").is_dir()), ("", True))
        check("make them again", does("make", "a/ü/c/"), "")
        check("make, but a file is there", does("make", "new.txt"), error("Failed", "new.txt"))
        check("make below a file", does("make", "new.txt/x") in (error("Failed", "new.txt/x"), error("NotFound", "new.txt/x")), True)
        check("write to a folder", does("write", "a", "x"), error("Failed", "a"))
        check("read a folder", does("read", "a"), error("Failed", "a"))
        check("remove a full folder", (does("remove", "a"), (folder / "a" / "ü" / "c").is_dir()), (error("NotEmpty", "a"), True))
        check("remove a missing one", does("remove", "no"), error("NotFound", "no"))
        check("remove an empty folder", (does("remove", "a/ü/c"), (folder / "a" / "ü" / "c").exists()), ("", False))
        check("remove a file", (does("remove", "new.txt"), (folder / "new.txt").exists()), ("", False))
        check("list", does("list", "."), "a|bad.txt|é 漢字.txt\n")
        check("list an empty folder", does("list", "a/ü"), "\n")
        check("list a missing folder", does("list", "no"), error("NotFound", "no"))
        check("list a file", does("list", "bad.txt"), error("NotFound", "bad.txt"))
        if not WINDOWS:
            (folder / "link").symlink_to("a", target_is_directory=True)
            check("remove a link, not the folder", (does("remove", "link"), (folder / "a" / "ü").is_dir(), (folder / "link").is_symlink()), ("", True, False))
            (folder / "nowhere").symlink_to("no")
            check("a link to nothing", (does("exists", "nowhere"), does("remove", "nowhere")), ("false\n", ""))
            locked = folder / "locked"
            locked.mkdir()
            (locked / "x").write_text("x")
            locked.chmod(0)
            if os.geteuid() != 0:
                for op, path in (("read", "locked/x"), ("write", "locked/x"), ("append", "locked/x"), ("list", "locked"), ("remove", "locked/x"), ("make", "locked/y")):
                    check(f"{op} without permission", does(op, path, "x"), error("NotAllowed", path))
                check("glob without permission", does("glob", "locked/*"), error("NotAllowed", "locked/"))
            else: print("NOT TESTED: files without permission, because root may do everything")
            locked.chmod(0o700)
        if pathlib.Path("/dev/full").exists():
            check("a full disk", [does(op, "/dev/full", "x" * n) for op in ("write", "append") for n in (1, 100000)], [error("DiskFull", "/dev/full")] * 4)
        else: print("NOT TESTED: a full disk, because this system has no /dev/full")

        # Names that fit a pattern.
        tree = folder / "tree"
        for path in ("a.txt", "b.TXT", "ab.gijk", "é.txt", ".hidden", "x/a.txt", "x/y/a.txt", "x/y/b.md", "x/.h/a.txt", "z/z/z/a.txt", "a[1].txt", "a-b"):
            (tree / path).parent.mkdir(parents=True, exist_ok=True)
            (tree / path).write_text("")
        def by_python(pattern):
            found = set(p.replace("\\", "/") for p in glob.glob(pattern, root_dir=folder, recursive=True))
            # On Windows, `*.txt` of Python also finds b.TXT. In Gijk, capital letters are other letters on every system.
            if pattern.endswith(".txt"): found = {p for p in found if not p.endswith(".TXT")}
            return "|".join(sorted((p for p in found if not p.endswith("/")), key=str.encode)) + "\n"
        patterns = ["tree/*", "tree/*.txt", "tree/?.txt", "tree/??.*", "tree/**/*.txt", "tree/**/a.txt", "tree/x/*", "tree/*/*", "tree/*/y/*.md", "tree/[ab]*", "tree/[!ab]*",
                    "tree/[a-f]*", "tree/a[[]1].txt", "tree/.*", "tree/.h*", "tree/**/z/**/a.txt", "tree/a.txt", "tree/no", "no/*", "tree/a.txt/*", "tree/*.no", "tree/[]-a]*", "tree/a*b*", "tree/***.txt"]
        for p in patterns: check(f"glob {p}", does("glob", p), by_python(p))
        check("glob with two //", does("glob", "tree//x/*"), "tree/x/a.txt|tree/x/y\n")
        check("glob everything", does("glob", "tree/x/**"), "tree/x/a.txt|tree/x/y|tree/x/y/a.txt|tree/x/y/b.md\n")
        check("glob with a whole path", does("glob", f"{tree.as_posix()}/x/*.txt"), f"{tree.as_posix()}/x/a.txt\n")
        check("glob nothing", does("glob", ""), "\n")

        # Letters: every character by itself, and words with them.
        dice = random.Random(5)
        python = lambda s: f"{s.upper()}\t{s.lower()}\t{' '.join(sorted(s.split(), key=str.encode))}"
        space = set(" \t\r\n\v\f")
        lines = ["", "ΑΣ ΑΣΑ Σ Α.Σ ΑΣ. ΑΣ'Α 1Σ ΑΣ\u0301 \u0345Σ İI ıi ß ŉ ﬃ Ǆ ǅ ǆ ᾳ", "Straße STRASSE", "zebra apple éclair Zoo apple"]
        letters = [chr(c) for c in range(0x21, 0x110000) if not 0xD800 <= c <= 0xDFFF and not chr(c).isspace()]
        if "15.1.0" == unicodedata.unidata_version:
            lines += ["".join(letters[i:i + 50]) for i in range(0, len(letters), 50) if any(c != c.lower() or c != c.upper() for c in letters[i:i + 50])]
            alphabet = "ΣΣΣσςΑα aA.'\u0301\u00ad:1İßﬁ\u2019ʰ" + "".join(dice.sample(letters[:3000], 40))
            lines += ["".join(dice.choice(alphabet) for _ in range(dice.randrange(1, 12))) for _ in range(20000)]
        else: print(f"NOT TESTED: the letters of Unicode 15.1, because this Python has Unicode {unicodedata.unidata_version}")
        ran = subprocess.run([program], input="".join(l + "\n" for l in lines).encode(), capture_output=True, env=env)
        check("letters", (ran.returncode, ran.stderr), (0, b""))
        wrong = [(l, g, python(l)) for l, g in zip(lines, ran.stdout.decode().split("\n")) if g != python(l)]
        check("large and small letters", (len(wrong), wrong[:3]), (0, []))

        # Sorting: many lengths, few different numbers, already sorted, and backwards.
        lists = [[dice.randrange(-r, r) for _ in range(n)] for n in [*range(0, 70), 100, 255, 256, 257, 1000, 5000] for r in (3, 10**6)]
        lists += [sorted(l) for l in lists[-8:]] + [sorted(l, reverse=True) for l in lists[-8:]]
        ran = subprocess.run([sorting], input="".join(" ".join(map(str, l)) + "\n" for l in lists).encode(), capture_output=True, env=env)
        check("sorting", (ran.returncode, ran.stderr), (0, b""))
        def floats(l):
            real = [x / 4 for x in l]
            if len(l) <= 2: return str(sorted(real))
            return str(sorted(real[:1] + real[2:]) + [float("nan")])
        for l, got in zip(lists, ran.stdout.decode().split("\n")): check(f"sort {l[:20]}", got, f"{sorted(l)}{floats(l)}{sorted(x & 255 for x in l)}")
    for p in problems[:20]: print(p[:3000])
    print(f"files, letters and sorting, with {CC}: {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
