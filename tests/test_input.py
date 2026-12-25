#!/usr/bin/env python3
"""Runs programs that read the keyboard, a pipe or the command line. Usage: test_input.py path/to/gijk C-COMPILER"""
import concurrent.futures, datetime, os, pathlib, subprocess, sys, tempfile, threading

import sanitizer

GIJK, CC = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
FILES = pathlib.Path(__file__).resolve().parent / "input"
WINDOWS = os.name == "nt"
problems = []

def check(name, got, want):
    if got != want: problems.append(f"{name}:\n--- got ---\n{got!r}\n--- want ---\n{want!r}\n-----------")

def run(program, given=b"", words=(), cwd=None, **more):
    source = {} if "stdin" in more else {"input": given}
    r = subprocess.run([program, *words], cwd=cwd, capture_output=True, env=ENV, timeout=300, **source, **more)
    return r.returncode, r.stdout.decode("utf-8", "replace"), r.stderr.decode("utf-8", "replace").replace("\r\n", "\n")

def most_memory(child):
    """The most memory that the process had, in bytes. It must have ended, and nobody may have waited for it yet."""
    if WINDOWS:
        import ctypes
        from ctypes import wintypes
        class Counters(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [(n, ctypes.c_size_t) for n in ("peak", "now", "a", "b", "c", "d", "file", "peak_file")]
        counters = Counters(cb=ctypes.sizeof(Counters))
        get = ctypes.WinDLL("kernel32", use_last_error=True).K32GetProcessMemoryInfo
        get.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
        child.wait()
        if not get(int(child._handle), ctypes.byref(counters), counters.cb): raise ctypes.WinError(ctypes.get_last_error())
        return counters.peak
    _, status, usage = os.wait4(child.pid, 0)
    child.returncode = os.waitstatus_to_exitcode(status)
    return usage.ru_maxrss * (1 if sys.platform == "darwin" else 1024)

def pipe(program, block, count):
    """Sends a block many times. Gives the output and the most memory."""
    child = subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    for _ in range(count): child.stdin.write(block)
    child.stdin.close()
    out = child.stdout.read().decode()
    memory = most_memory(child)
    check("exit code of a large pipe", child.returncode, 0)
    return out, memory

def programs(ask, lines, words, folder):
    first, second = "First number: ", "Second number: "
    check("asks again", run(ask, b"abc\n1.5\n\n99999999999999999999\n 20 \r\n\xff\n22"),
          (0, f'{first}"abc" is not a number, please try again\n{first}"1.5" is not a whole number, please try again\n'
              f'{first}"" is not a number, please try again\n{first}"99999999999999999999" is too large for its type, please try again\n'
              f"{first}{second}I cannot read that.\n{second}The sum is 42\n", ""))
    check("the input ends", run(ask, b"20\n"), (1, first + second, "error: the input has ended\n"))
    check("no input", run(ask), (1, first, "error: the input has ended\n"))

    count = lambda n, size, longest, wrong=0: (0, f"{n} lines, {size} bytes, longest {longest}, wrong {wrong}\n", "")
    check("no lines", run(lines), count(0, 0, 0))
    check("one empty line", run(lines, b"\n"), count(1, 0, 0))
    check("ends of lines", run(lines, b"a\r\nbc\n\r\n\r\r\nd"), count(5, 5, 2))
    check("a zero byte and Ctrl-Z are text", run(lines, b"a\0b\n\x1a\nlast\n"), count(3, 8, 4))
    check("every language", run(lines, "é漢😀\n".encode()), count(1, 9, 9))
    # Half a character, a byte that never comes, too long, half of a pair, past the last character. The good line stays.
    check("wrong UTF-8", run(lines, b"\xc3\n\xff\n\xc0\x80\n\xed\xa0\x80\n\xf4\x90\x80\x80\ngood\n\xe6\xbc"), count(1, 4, 4, 6))
    if not WINDOWS:
        failed = "error: the input could not be read\n"
        check("a folder as input", run(lines, stdin=os.open(folder, os.O_RDONLY)), (1, "", failed))
        closed = subprocess.run(["sh", "-c", '"$0" <&-', lines], capture_output=True, env=ENV)
        check("closed input", (closed.returncode, closed.stderr.decode()), (1, failed))

    (folder / "é 漢字.txt").write_text("Салом, 世界!\n", encoding="utf-8")
    given = ["a b", "", "é漢😀", 'say "hi"', "back\\", 'b\\"c', "\\\\two\\\\ words\\\\", "tab\there", "é 漢字.txt", "нет.txt"]
    shown = lambda w: '"' + w.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t") + '"'
    code, out, err = run(words, words=given, cwd=folder)
    *start, moment = out.splitlines()
    check("words of the command line", (code, start, err), (0, ["[" + ", ".join(map(shown, given)) + "]", "Салом, 世界!", 'FileError.NotFound(path: "нет.txt")'], ""))
    now = datetime.datetime.now(datetime.timezone.utc)
    age = now - datetime.datetime.strptime(moment, "%Y-%m-%d %H:%M:%S UTC").replace(tzinfo=datetime.timezone.utc)
    check("the time of now", abs(age) < datetime.timedelta(seconds=60), True)
    if not WINDOWS:
        check("words that are not text", run(words, words=[b"\xffa", b"b\xc3", b"\xe6\xbc", b"c\x80\x80d", "é".encode()])[1].splitlines()[0],
              '["\ufffda", "b\ufffd", "\ufffd", "c\ufffdd", "é"]')
        through_gijk = subprocess.run([GIJK, "run", f"--cc={CC}", FILES / "words.gijk", "-O3", "a b"], capture_output=True, encoding="utf-8")
        check("gijk run gives words on", through_gijk.stdout.splitlines()[:1], ['["-O3", "a b"]'])

def keyboard(ask):
    """A terminal, where the question must be there before the answer."""
    import pty
    top, bottom = pty.openpty()
    child = subprocess.Popen([ask], stdin=bottom, stdout=bottom, stderr=bottom, env=ENV)
    os.close(bottom)
    out = b""
    def until(end):
        nonlocal out
        while not out.endswith(end): out += os.read(top, 1000)
    stop = threading.Timer(60, child.kill)
    stop.start()
    try:
        until(b"First number: ")
        os.write(top, b"4x\n")
        until(b"again\r\nFirst number: ")
        os.write(top, b"40\n")
        until(b"Second number: ")
        os.write(top, b"2\n")
        until(b"The sum is 42\r\n")
        check("typed input", child.wait(), 0)
    except OSError: check("typed input", out, "everything")
    finally:
        stop.cancel()
        os.close(top)

def large(lines):
    """1 GB through a pipe, and one very long line."""
    block = b"".join(b"%d %s\n" % (i, b"x" * (i % 150)) for i in range(12000))
    size, count = len(block), 2**30 // len(block) + 1
    out, small = pipe(lines, block, 1)
    out, memory = pipe(lines, block, count)
    longest = max(map(len, block.split(b"\n")))
    check("1 GB", out, f"{12000 * count} lines, {(size - 12000) * count} bytes, longest {longest}, wrong 0\n")
    print(f"most memory, at most (it counts Python until the program starts): for {size / 1e6:.1f} MB: {small / 1e6:.1f} MB, for {size * count / 1e9:.2f} GB: {memory / 1e6:.1f} MB")
    check("the memory stays flat", memory - small < 2_000_000, True)
    out, _ = pipe(lines, b"y" * 1_000_000, 100)
    check("a line of 100 MB", out, "1 lines, 100000000 bytes, longest 100000000, wrong 0\n")

def main():
    global ENV
    ENV = sanitizer.environment(CC)
    with tempfile.TemporaryDirectory() as t:
        temp = pathlib.Path(t)
        def build(name, *flags):
            out = temp / (name + "".join(flags) + ".exe")
            made = subprocess.run([GIJK, "build", f"--cc={CC}", *flags, "-o", out, FILES / f"{name}.gijk"], capture_output=True, encoding="utf-8")
            if made.returncode != 0: sys.exit(made.stderr)
            return out
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
            names = ["ask_again", "lines", "words"]
            fast = list(pool.map(build, names))
            safe = list(pool.map(lambda n: build(n, "--sanitize"), names))
            jobs = [pool.submit(large, fast[1])]
            for i, made in enumerate((fast, safe)):
                (temp / str(i)).mkdir()
                jobs.append(pool.submit(programs, *made, temp / str(i)))
                if not WINDOWS: jobs.append(pool.submit(keyboard, made[0]))
            for j in jobs: j.result()
    for p in problems: print(p)
    print(f"programs with input, with {CC}: {len(problems)} problems")
    sys.exit(1 if problems else 0)

main()
