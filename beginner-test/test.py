#!/usr/bin/env python3
"""The clock and the checks of the beginner test. TASK.md explains it.

  test.py start            starts the clock and writes expenses.txt
  test.py check 1          looks at part 1, 2, 3 or 4 of expenses.gijk
  test.py stuck "words"    keeps a note
  test.py finish           shows everything, and writes result.txt

It records minutes, error numbers and the notes. No name, no date, no path and no code. Nothing is sent anywhere."""
import collections, json, os, pathlib, platform, re, subprocess, sys, tempfile, time

RECORD = pathlib.Path("record.json")
PROGRAM = pathlib.Path("expenses.gijk")
SAMPLE = "food 12.50\nbus 2.40\nfood 7\nbook twelve\nfilm 9.99\n"
# Not the numbers of the page, so that a program must really read the file.
OTHER = "tea 3.25\nrent 410\ntea\nbooks 18.90\ntea 1.05\nmusic free\nrent 12.5\n"

LINES = ["7 lines"]
SUMS = LINES + ["line 3 is wrong", "line 6 is wrong", "5 expenses, 445.70 in total"]
KINDS = SUMS + ["books: 18.90", "rent: 422.50", "tea: 4.30"]
# For each part: what is typed, and the lines that must come
PARTS = {1: [("", LINES)], 2: [("", SUMS)], 3: [("", KINDS)], 4: [("tea\n", KINDS + ["Which one? tea: 4.30"]), ("car\n", KINDS + ["Which one? nothing for car"])]}

def load():
    if not RECORD.exists(): sys.exit("Start the clock first: test.py start")
    return json.loads(RECORD.read_text(encoding="utf-8"))

def save(record): RECORD.write_text(json.dumps(record), encoding="utf-8")

def minutes(record): return round((time.time() - record["start"]) / 60, 1)

def gijk(*args, **more):
    command = [os.environ.get("GIJK", "gijk"), *args]
    try: return subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace", timeout=60, **more)
    except FileNotFoundError: sys.exit("`gijk` was not found. Is it installed, and is this a new terminal?")

def start():
    if RECORD.exists(): sys.exit("The clock is running already. For a new test, use a new folder.")
    pathlib.Path("expenses.txt").write_text(SAMPLE, encoding="utf-8")
    save({"start": time.time(), "checks": [], "stuck": []})
    print("The clock is running. expenses.txt is ready. Good luck!")

def look(part):
    """What is wrong, or nothing. And the numbers of the errors."""
    if not PROGRAM.exists(): return "There is no expenses.gijk in this folder.", []
    checked = gijk("check", str(PROGRAM))
    if checked.returncode != 0:
        return checked.stderr + checked.stdout, re.findall(r"^error\[(E\d+)\]", checked.stderr + checked.stdout, re.M)
    with tempfile.TemporaryDirectory() as folder:
        pathlib.Path(folder, "expenses.txt").write_text(OTHER, encoding="utf-8")
        for typed, wanted in PARTS[part]:
            try: ran = gijk("run", str(PROGRAM.resolve()), cwd=folder, input=typed)
            except subprocess.TimeoutExpired: return "The program did not end within a minute.", []
            # Part 1 and 2 may also be checked when later parts are there already.
            came = [line.rstrip() for line in ran.stdout.splitlines()]
            if came[:len(wanted)] != wanted:
                more = "" if not ran.stderr else "\nand this message:\n" + ran.stderr
                return "The file was:\n" + OTHER + "\nExpected:\n" + "\n".join(wanted) + "\n\nYour program showed:\n" + "\n".join(came) + more, []
    return "", []

def check(part):
    record = load()
    problem, codes = look(part)
    record["checks"].append({"part": part, "minute": minutes(record), "ok": not problem, "codes": codes})
    save(record)
    if problem: print(problem + "\n\nNot yet. Try again.")
    else: print(f"Part {part} works, after {minutes(record)} minutes." + (" That was the last one. Now: test.py finish" if part == 4 else ""))
    return 1 if problem else 0

def stuck(words):
    record = load()
    record["stuck"].append({"minute": minutes(record), "words": words})
    save(record)
    print("Noted, thank you.")

def finish():
    record = load()
    done = {c["part"]: c["minute"] for c in reversed(record["checks"]) if c["ok"]}
    codes = collections.Counter(code for c in record["checks"] for code in c["codes"])
    lines = [f"system: {platform.system()}", f"ended after: {minutes(record)} minutes"]
    lines += [f"part {p}: " + (f"done after {done[p]} minutes" if p in done else "not done") + f", {sum(c['part'] == p for c in record['checks'])} checks" for p in PARTS]
    lines.append("finished within one hour: " + ("yes" if done.get(4, 61) <= 60 else "no"))
    lines.append("errors at the checks: " + (", ".join(f"{c} ({n})" for c, n in codes.most_common()) or "none"))
    lines += [f"stuck after {s['minute']} minutes: {s['words']}" for s in record["stuck"]]
    text = "\n".join(lines) + "\n"
    pathlib.Path("result.txt").write_text(text, encoding="utf-8")
    print(text + "\nThis is all that was recorded. It is in result.txt. Nothing was sent anywhere.")

def main(args):
    if args == ["start"]: return start()
    if len(args) == 2 and args[0] == "check" and args[1] in "1234": return check(int(args[1]))
    if len(args) >= 2 and args[0] == "stuck": return stuck(" ".join(args[1:]))
    if args == ["finish"]: return finish()
    sys.exit(__doc__)

sys.stdout.reconfigure(errors="replace")  # a window of Windows may not know every letter
sys.exit(main(sys.argv[1:]))
