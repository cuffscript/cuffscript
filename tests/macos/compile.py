#!/usr/bin/env python3
"""Compiles the project for macOS on any machine, with Zig (https://ziglang.org), which carries the macOS headers and libc++.

    python3 -m pip install -r tests/macos/requirements.txt    # once, about 400 MB; or install Zig itself
    python3 tests/macos/compile.py [--zig PATH] [--jobs N]

Every program of the repository is compiled and linked for Apple silicon and for Intel, with warnings as errors. Nothing is
run: a fault that shows only when the program runs is for the macOS runner of the `Build and Test` workflow to find. The exit status is 0, 1 when something does not compile, and 77 when there is no Zig.
"""

import argparse
import concurrent.futures
import glob
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TARGETS = ("aarch64-macos", "x86_64-macos")
FLAGS = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-O1", "-DNDEBUG", "-I."]


def find_zig(given):
    if given:
        return [given]
    if shutil.which("zig"):
        return ["zig"]
    if importlib.util.find_spec("ziglang"):
        return [sys.executable, "-m", "ziglang"]
    print("Zig was not found. Install it with:\n    python3 -m pip install -r tests/macos/requirements.txt", file=sys.stderr)
    sys.exit(77)


def build(zig, target, source, folder):
    name = source.replace("/", "_") + "." + target
    command = zig + ["c++", "-target", target] + FLAGS + ["-o", os.path.join(folder, name), source]
    done = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return done.returncode, done.stdout.decode("utf-8", "replace")


def main():
    parser = argparse.ArgumentParser(description="Compile the project for macOS with Zig; nothing is run.")
    parser.add_argument("--zig", help="the zig program to use")
    parser.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 1), help="how many to compile at once")
    args = parser.parse_args()
    zig = find_zig(args.zig)

    sources = ["main.cpp", "cli/main.cpp", "formatter/main.cpp", "examples/embedding/host.cpp"]
    sources += sorted(os.path.relpath(p, ROOT).replace(os.sep, "/") for p in glob.glob(os.path.join(ROOT, "tests", "unit", "*.cpp")))
    failed = 0
    with tempfile.TemporaryDirectory(prefix="cuff_macos_") as folder, concurrent.futures.ThreadPoolExecutor(max(1, args.jobs)) as pool:
        work = [(t, s, pool.submit(build, zig, t, s, folder)) for t in TARGETS for s in sources]
        for target, source, job in work:
            status, output = job.result()
            print(("ok    " if status == 0 else "FAIL  ") + target + "  " + source, flush=True)
            if status != 0:
                failed += 1
                print("\n".join(output.splitlines()[:40]))
    print("\n{} compiled, {} failed".format(len(work) - failed, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
