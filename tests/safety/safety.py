#!/usr/bin/env python3
"""Random programs with fields, maps, sets, enums, texts, errors, `break` and early `return`, for the memory rules.

Usage: safety.py path/to/gijk C-COMPILER [programs] [first seed]

1. generate.py makes programs that break the rules by chance. gijk names the lines, and these statements are taken out until
   gijk accepts the program. So the programs that are left are as close to the border as they can be.
2. Every accepted program is built with the address and undefined behaviour sanitizers and run with several inputs. It also
   compares what every view shows with what it showed at first, because memory can change without being freed.
3. planted.py puts known mistakes between the statements of accepted programs. gijk must reject each one, in its lines.

The smallest program that goes wrong is saved in tests/unsound. There is no verdict of a model to compare with, so this is a
test and not a proof: see SOUNDNESS.md."""
import collections, concurrent.futures, json, os, pathlib, random, re, shutil, subprocess, sys, tempfile, time

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE.parent))
import generate, planted, sanitizer

BATCH = 100  # programs in one file
INPUTS = (0, 1, 2, 3, 4, 7)
HEAD = generate.HEADER.splitlines()

def text(data): return data.decode("utf-8", "replace").replace("\r\n", "\n")

def lines_of(programs):
    out = list(HEAD)
    for p in programs:
        p.first = len(out)
        for f in p.functions: f.render(out)
        p.last = len(out)
    return out

class Program:
    def __init__(self, seed, number):
        self.name, self.functions = f"{seed}_{number}", generate.program(seed, number)
        self.call = self.functions[-1].name

def check(gijk, folder, lines):
    """Every error as (code, line from 0, lines of its notes)."""
    path = folder / "check.gijk"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    ran = subprocess.run([gijk, "check", "--json", path.name], cwd=folder, capture_output=True)
    if ran.returncode not in (0, 1) or ran.stderr: sys.exit(f"gijk check stopped with code {ran.returncode}\n{text(ran.stderr)[:3000]}")
    line = lambda x: x["span"]["start"]["line"] - 1
    found = [(d["code"], line(d), [line(n) for n in d["notes"]]) for d in json.loads(text(ran.stdout))["diagnostics"] if d["severity"] == "error"]
    if (ran.returncode == 1) != bool(found): sys.exit("gijk check has another exit code than its messages")
    return found

def around(f, line):
    """The smallest statement around the line."""
    found = [n for n in f.body.walk() if n.first <= line < n.last and n.kind != "arm"]
    if not found: sys.exit(f"an error at the head of {f.name}")
    return min(found, key=lambda n: n.last - n.first)

def guilty(f, line, notes):
    """The statement to take out. A `return` becomes a simple one first, and gives None."""
    n = around(f, line)
    if n.kind not in ("leave", "last return"): return n
    plain = n.parts[0] if n.parts[0] in ("break", "continue") else f.end or "return"
    if n.parts != [plain]:
        n.parts = [plain]
        return None
    # The mistake is above it. A note names the line, except when a part of an `inout` parameter is missing.
    if above := [x for x in notes if f.first < x < n.first]: return around(f, max(above))
    lent = re.compile(r"\b(" + "|".join(f"p{i}" for i, (_, how) in enumerate(f.params) if how != "view") + r")\b")
    before = sorted((m for m in f.body.walk() if m.first < n.first and m.kind not in ("arm", "leave")), key=lambda m: m.first)
    if not before: sys.exit(f"gijk rejects {f.name} without a statement in it")
    return ([m for m in before if any(isinstance(x, str) and lent.search(x) for x in m.parts)] or before)[-1]

def repair(gijk, folder, programs, codes):
    """Takes statements out until gijk accepts all programs."""
    for turn in range(60):
        errors = check(gijk, folder, lines_of(programs))
        if not errors: return
        if turn == 0: codes.update(c for c, _, _ in errors)
        for p in programs:
            for f in p.functions:
                bad = set()
                mine = [(l, notes) for _, l, notes in errors if f.first <= l < f.last]
                for l, notes in {around(f, l): (l, notes) for l, notes in mine}.values(): bad.add(guilty(f, l, notes)) # one for each statement
                bad.discard(None)
                f.body.drop(bad)
    lines = lines_of(programs)
    if os.environ.get("KEEP"): shutil.copy(folder / "check.gijk", os.environ["KEEP"])
    sys.exit("the repair of a batch does not end\n" + "\n".join(f"{c}: {lines[l]}" for c, l, _ in errors))

def source(programs):
    calls = [f"    {p.call}({n}) catch |e|:\n        look(\"{{e}}\")" for p in programs for n in INPUTS]
    return "\n".join(lines_of(programs) + ["pub fn main():", *calls, '    print("done")', ""])

def run(gijk, cc, folder, programs):
    """Builds the programs with sanitizers and runs them. Gives what went wrong, or nothing."""
    (folder / "run.gijk").write_text(source(programs), encoding="utf-8", newline="\n")
    exe = folder / "run.exe"
    exe.unlink(missing_ok=True)
    built = subprocess.run([gijk, "build", "-O0", "--sanitize", f"--cc={cc}", "-o", exe.name, "run.gijk"], cwd=folder, capture_output=True)
    if built.returncode != 0: return "gijk build failed\n" + text(built.stderr)[:3000]
    try: ran = subprocess.run([exe], cwd=folder, capture_output=True, timeout=300, env=ENV)
    except subprocess.TimeoutExpired: return "still running after 300 seconds"
    if ran.returncode == 0 and text(ran.stdout) == "done\n" and not ran.stderr: return ""
    return f"exit code {ran.returncode}\n{text(ran.stdout)[:1000]}{text(ran.stderr)[:3000]}"

def blame(gijk, cc, folder, programs):
    """Halves the programs until one is left that goes wrong."""
    problem = run(gijk, cc, folder, programs)
    if not problem or len(programs) == 1: return [(programs[0], problem)] if problem else []
    half = len(programs) // 2
    return blame(gijk, cc, folder, programs[:half]) or blame(gijk, cc, folder, programs[half:])

def shrink(gijk, cc, folder, program):
    """Takes statements out for as long as the program is accepted and still goes wrong."""
    again = True
    while again:
        again = False
        for f in program.functions:
            for n in sorted(f.body.walk(), key=lambda n: -sum(1 for b in n.blocks() for _ in b.walk())):
                if n.kind in ("arm", "leave", "last return"): continue
                holder = next((b for b in blocks(f.body) if n in b.nodes), None)
                if holder is None: continue
                at = holder.nodes.index(n)
                del holder.nodes[at]
                if not check(gijk, folder, lines_of([program])) and run(gijk, cc, folder, [program]): again = True
                else: holder.nodes.insert(at, n)
    return program

def blocks(block):
    yield block
    for n in block.nodes:
        for b in n.blocks(): yield from blocks(b)

def plant(gijk, folder, programs, rng, counts):
    """Gives (program, name) for every planted mistake that gijk does not see."""
    places = []
    for p in programs:
        f = rng.choice(p.functions)
        block = rng.choice(list(blocks_with_statements(f.body)))
        name, node = planted.pick(rng, f"{p.name.split('_')[1]}")
        ends = [i for i, n in enumerate(block.nodes) if n.kind in ("leave", "last return")]
        block.nodes.insert(rng.randrange((ends[0] if ends else len(block.nodes)) + 1), node)
        places.append((p, name, node))
        counts[name] += 1
    lines = lines_of(programs)
    errors = check(gijk, folder, lines)
    if other := [f"{c}: {lines[l]}" for c, l, _ in errors if not c.startswith("E03")]: sys.exit("a planted mistake is not about memory\n" + "\n".join(other))
    found = [l for _, l, _ in errors]
    return [(p, name) for p, name, n in places if not any(n.first <= l < n.last for l in found)]

def blocks_with_statements(body): return [b for b in blocks(body) if not any(n.kind == "arm" for n in b.nodes)]

def batch(gijk, cc, seed, first, count):
    codes, kinds, counts = collections.Counter(), collections.Counter(), collections.Counter()
    with tempfile.TemporaryDirectory() as t:
        folder = pathlib.Path(t)
        programs = [Program(seed, first + i) for i in range(count)]
        repair(gijk, folder, programs, codes)
        for p in programs:
            for f in p.functions: kinds.update(n.kind for n in f.body.walk())
        wrong = []
        if found := blame(gijk, cc, folder, programs):
            program, why = found[0]
            program = shrink(gijk, cc, folder, program)
            wrong.append((program.name, why, source([program])))
        missed = [(p.name, name, source([p])) for p, name in plant(gijk, folder, programs, random.Random(f"{seed}/{first}"), counts)]
    return codes, kinds, counts, wrong, missed

def save(found, what):
    name, why, code = min(found, key=lambda x: len(x[2]))
    path = HERE.parent / "unsound" / f"safety_{name}.gijk"
    path.write_text("".join(f"// {line}\n" for line in why.splitlines()[:12]) + code, encoding="utf-8", newline="\n")
    print(f"{what}: the smallest is in {path}")

def main():
    global ENV
    if len(sys.argv) < 3: sys.exit(__doc__)
    gijk, cc = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 300
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 1
    if shutil.which(cc) is None: sys.exit(f"{cc} is not installed")
    ENV = sanitizer.environment(cc)
    begin = time.time()
    codes, kinds, counts, wrong, missed = collections.Counter(), collections.Counter(), collections.Counter(), [], []
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
        for c, k, n, w, m in pool.map(lambda i: batch(gijk, cc, seed, i, min(BATCH, count - i)), range(0, count, BATCH)):
            codes += c; kinds += k; counts += n; wrong += w; missed += m
    print(f"{count} programs with {sum(kinds.values())} statements, {time.time() - begin:.0f} seconds")
    print("broken rules before the repair:", ", ".join(f"{c} {n}" for c, n in sorted(codes.items())))
    print("statements that were run:", ", ".join(f"{k} {n}" for k, n in kinds.most_common()))
    print(f"programs that went wrong: {len(wrong)}; planted mistakes: {sum(counts.values())} of {len(counts)} kinds, not seen: {len(missed)}")
    for name, why, _ in wrong[:10]: print(f"  {name}: " + " / ".join(why.splitlines()[:3]))
    for name, n in collections.Counter(name for _, name, _ in missed).items(): print(f"  not seen {n} times: {name}")
    if wrong: save(wrong, "went wrong")
    if missed: save(missed, "not seen")
    sys.exit(1 if wrong or missed or count == 0 else 0)

main()
