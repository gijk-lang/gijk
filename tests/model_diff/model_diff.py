#!/usr/bin/env python3
"""Compares gijk with the Lean model on random programs.

Usage: model_diff.py path/to/gijk C-COMPILER --sample
       model_diff.py path/to/gijk C-COMPILER path/to/fuzz [programs] [first seed]

proofs/Fuzz.lean makes the programs and writes the verdict of the model in front of each one. gijk must accept and reject
the same ones. Every accepted program is also built with the address sanitizer and run with several inputs.

--sample takes the programs of sample.gijk, which is what ctest does, because it needs no Lean. See README.md for the rest.
When something is wrong, the smallest program goes to tests/unsound (gijk accepts too much, or the sanitizer reports
something) or to tests/too_strict (gijk rejects too much).
"""
import collections, concurrent.futures, os, pathlib, re, shutil, subprocess, sys, tempfile, threading, time

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE.parent))
import sanitizer

BATCH = 250  # programs in one file
INPUTS = (1, 7, 99, 12345)
Program = collections.namedtuple("Program", "id accept text")

def text(data): return data.decode("utf-8", "replace").replace("\r\n", "\n")

def split(source):
    """The part that all programs share, and the programs."""
    header, *parts = re.split(r"^// #(?=\d+ (?:accept|reject)$)", source, flags=re.M)
    programs = []
    for p in parts:
        first, body = p.split("\n", 1)
        number, verdict = first.split()
        programs.append(Program(number, verdict == "accept", body))
    return header, programs

def file_of(header, programs, inputs=INPUTS):
    calls = "".join(f"    p{p.id}_0({n}, 0)\n" for p in programs for n in inputs)
    return header + "".join(p.text for p in programs) + "\npub fn main():\n" + calls + '    print("done")\n'

def verdicts(gijk, header, programs, folder):
    """The programs that gijk rejects, each with the first error."""
    path = folder / "check.gijk"
    path.write_text(file_of(header, programs), encoding="utf-8", newline="\n")
    ran = subprocess.run([gijk, "check", path.name], cwd=folder, capture_output=True)
    errors = text(ran.stderr)
    starts, line = [], header.count("\n")
    for p in programs:
        starts.append(line)
        line += p.text.count("\n")
    end, found = line, {}
    places = re.findall(r"^(error\[\w+\]: .*)\n +--> check\.gijk:(\d+):", errors, re.M)
    if ran.returncode not in (0, 1) or len(places) != len(re.findall(r"^error", errors, re.M)) or (ran.returncode == 1) != bool(places):
        sys.exit(f"gijk stopped with code {ran.returncode}\n{errors[:3000]}")
    for message, at in places:
        at = int(at) - 1
        if not header.count("\n") <= at < end: sys.exit(f"an error outside the programs\n{message}")
        found.setdefault(programs[max(i for i, s in enumerate(starts) if s <= at)].id, message)
    return found

def run(gijk, cc, header, programs, folder):
    """Builds the programs with sanitizers and runs them. Gives what went wrong, or nothing."""
    (folder / "run.gijk").write_text(file_of(header, programs), encoding="utf-8", newline="\n")
    exe = folder / "run.exe"
    exe.unlink(missing_ok=True)
    built = subprocess.run([gijk, "build", "-O0", "--sanitize", f"--cc={cc}", "-o", exe.name, "run.gijk"], cwd=folder, capture_output=True)
    if built.returncode != 0: return "gijk build failed\n" + text(built.stderr)[:3000]
    try: ran = subprocess.run([exe], cwd=folder, capture_output=True, timeout=300, env=ENV)
    except subprocess.TimeoutExpired: return "still running after 300 seconds"
    if ran.returncode == 0 and text(ran.stdout) == "done\n" and not ran.stderr: return ""
    return f"exit code {ran.returncode}\n{text(ran.stderr)[:3000]}"

def blame(gijk, cc, header, programs, folder):
    """Halves the programs until one is left that goes wrong."""
    problem = run(gijk, cc, header, programs, folder)
    if not problem or len(programs) == 1: return [(programs[0], problem)] if problem else []
    half = len(programs) // 2
    return blame(gijk, cc, header, programs[:half], folder) or blame(gijk, cc, header, programs[half:], folder)

def batch(gijk, cc, header, programs):
    with tempfile.TemporaryDirectory() as t:
        folder = pathlib.Path(t)
        rejected = verdicts(gijk, header, programs, folder)
        strict = [(p, rejected[p.id]) for p in programs if p.accept and p.id in rejected]
        loose = [(p, "gijk accepts it and the model does not") for p in programs if not p.accept and p.id not in rejected]
        accepted = [p for p in programs if p.id not in rejected]
        wrong = blame(gijk, cc, header, accepted, folder) if accepted else []
    return len(programs), len(accepted), strict, loose, wrong

def save(kind, header, found):
    if not found: return
    program, why = min(found, key=lambda x: len(x[0].text))
    folder = HERE.parent / kind
    folder.mkdir(exist_ok=True)
    path = folder / f"model_diff_{program.id}.gijk"
    note = "".join(f"// {line}\n" for line in why.splitlines()[:12])
    path.write_text(note + file_of(header, [program]), encoding="utf-8", newline="\n")
    print(f"the smallest is in {path}")

def main():
    global ENV
    if len(sys.argv) < 4: sys.exit(__doc__)
    gijk, cc, source = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2], sys.argv[3]
    if shutil.which(cc) is None: sys.exit(f"{cc} is not installed")
    ENV = sanitizer.environment(cc)
    count = int(sys.argv[4]) if len(sys.argv) > 4 else 100000
    seed = int(sys.argv[5]) if len(sys.argv) > 5 else 1
    workers = os.cpu_count() or 2
    begin, total, accepted, strict, loose, wrong = time.time(), 0, 0, [], [], []
    room = threading.Semaphore(2 * workers)  # so that the programs do not all wait in memory

    def job(header, programs):
        try: return batch(gijk, cc, header, programs)
        finally: room.release()

    def batches():
        if source == "--sample":
            header, programs = split((HERE / "sample.gijk").read_text(encoding="utf-8"))
            for i in range(0, len(programs), BATCH): yield header, programs[i:i + BATCH]
            return
        for i in range(0, count, BATCH):
            made = subprocess.run([source, "print", str(min(BATCH, count - i)), str(seed + i // BATCH)], capture_output=True, check=True)
            yield split(text(made.stdout))

    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        jobs = []
        for header, programs in batches():
            room.acquire()
            jobs.append(pool.submit(job, header, programs))
        for j in jobs:
            n, ok, s, l, w = j.result()
            total, accepted = total + n, accepted + ok
            strict += s; loose += l; wrong += w
    print(f"{total} programs, gijk accepts {accepted}, {time.time() - begin:.0f} seconds")
    print(f"rejected by gijk only: {len(strict)}; accepted by gijk only: {len(loose)}; sanitizer reports: {len(wrong)}")
    for p, why in (strict + loose + wrong)[:10]: print(f"  #{p.id}: {why.splitlines()[0]}")
    save("too_strict", header, strict)
    save("unsound", header, loose + wrong)
    sys.exit(1 if strict or loose or wrong or total == 0 else 0)

main()
