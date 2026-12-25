#!/usr/bin/env python3
"""Compiles and runs the C tests of runtime/gijk_rt.h. Usage: test_runtime.py C-COMPILER"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

CC, HERE = sys.argv[1], pathlib.Path(__file__).resolve().parent
WINDOWS, MAC = os.name == "nt", sys.platform == "darwin"
TEST, BARE = HERE / "runtime_test.c", HERE / "runtime_bare.c"
FLAGS = ["-Wall", "-Wextra", "-Werror", "-Wshadow"]
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]

def run(words, folder, **more):
    r = subprocess.run([str(w) for w in words], cwd=folder, capture_output=True, text=True, **more)
    if r.returncode != 0: sys.exit(f"{' '.join(map(str, words))}\ngave {r.returncode}\n{r.stdout}{r.stderr}")
    return r.stdout

with tempfile.TemporaryDirectory() as d:
    probe = pathlib.Path(d) / "probe.c"
    probe.write_text("typeof(nullptr) *p = nullptr;\n")
    standard = [s for s in ("-std=c23", "-std=c2x") if subprocess.run([CC, s, "-fsyntax-only", probe], capture_output=True).returncode == 0]
    if not standard: sys.exit(f"{CC} does not know C23")
    if "clang" not in run([CC, "--version"], d): FLAGS += ["-Wno-clobbered", "-Wno-psabi"] # setjmp in the test, and old gcc versions
    base = [CC, standard[0], *FLAGS]
    for mode in (["-O0", "-g", *([] if WINDOWS else SANITIZE)], ["-O3"]):
        run([*base, *mode, TEST, "-o", "test.exe", *([] if WINDOWS else ["-lm"])], d)
        out = run([pathlib.Path(d) / "test.exe", TEST], d, env=dict(os.environ, ASAN_OPTIONS=f"detect_leaks={0 if MAC else 1}"))
        if out.strip() != "all checks passed": sys.exit(out)
        print("hosted", *mode[:1], "ok")
    run([*base, "-O2", "-ffreestanding", "-c", BARE, "-o", "bare.o"], d)
    print("freestanding ok")
    targets = subprocess.run([CC, "--print-targets"], capture_output=True, text=True).stdout
    if "wasm32" in targets:
        run([*base, "--target=wasm32", "-O2", "-ffreestanding", "-c", BARE, "-o", "bare-wasm.o"], d)
        print("wasm32 compiles")
    version = re.search(r"clang version (\d+)", run([CC, "--version"], d))
    if "wasm32" in targets and version and (shutil.which(f"wasm-ld-{version[1]}") or not CC[-1].isdigit() and shutil.which("wasm-ld")):
        run([*base, "--target=wasm32", "-O2", "-ffreestanding", "-nostdlib", "-Wl,--no-entry", "-Wl,--export=gijk_bare_test", BARE, "-o", "bare.wasm"], d)
        if shutil.which("node"):
            js = 'WebAssembly.instantiate(require("fs").readFileSync("bare.wasm")).then(r => console.log(r.instance.exports.gijk_bare_test()))'
            if (out := run(["node", "-e", js], d).strip()) != "4950": sys.exit(f"wasm32 gave {out}")
        print("wasm32 runs")
