"""What the test scripts need to run programs with the address sanitizer on every system."""
import os, pathlib, subprocess, sys

def environment(cc):
    """The variables for a program that was built with -fsanitize=address by this compiler."""
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=" + ("1" if sys.platform == "linux" else "0")) # only Linux can look for leaks
    if os.name == "nt":
        # Without this the sanitizer reports a full stack itself, before the runtime of gijk can. Another bad access that
        # it does not check still ends the program with an error code, and every use of freed memory is still reported.
        env["ASAN_OPTIONS"] += ":handle_segv=0"
        # The sanitizer is a DLL in a folder of the compiler.
        found = subprocess.run([cc, "-print-file-name=clang_rt.asan_dynamic-x86_64.dll"], capture_output=True, text=True).stdout.strip()
        folders = [pathlib.Path(found).parent] if pathlib.Path(found).is_file() else []
        resources = subprocess.run([cc, "-print-resource-dir"], capture_output=True, text=True).stdout.strip()
        folders += [p.parent for p in pathlib.Path(resources).rglob("clang_rt.asan_dynamic*.dll")]
        if not folders: sys.exit(f"the address sanitizer of {cc} is not installed")
        env["PATH"] = os.pathsep.join([*map(str, dict.fromkeys(folders)), env["PATH"]])
    return env
