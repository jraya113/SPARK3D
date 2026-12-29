#!/usr/bin/env python3
"""Compares simulations with textbook answers on this computer, and prints how far off each one is.

    python3 scripts/run_simulation_benchmarks.py                      looks in build/ for the newest build
    python3 scripts/run_simulation_benchmarks.py build/linux-gcc-release

Build the target spark3d_simulation_benchmarks first. It needs CalculiX, which scripts/setup_tools
installs, and fails without it. Ends with 0 only when every result is within its limit.
"""

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAMES = ("spark3d_simulation_benchmarks", "spark3d_simulation_benchmarks.exe")


def find_program(folder):
    """The newest program in a build folder, or in one of the build folders inside it."""
    found = [path for name in NAMES for pattern in (f"tests/{name}", f"*/tests/{name}") for path in folder.glob(pattern)]
    return max(found, key=lambda path: path.stat().st_mtime, default=None)


def main():
    if len(sys.argv) > 2 or sys.argv[1:] in (["-h"], ["--help"]):
        print(__doc__.strip())
        return 2
    folder = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else ROOT / "build"
    program = find_program(folder)
    if program is None:
        print(f"There is no {NAMES[0]} in {folder}. Build it first:\n"
              f"    cmake --build --preset <preset> --target {NAMES[0]}", file=sys.stderr)
        return 2
    environment = dict(os.environ)
    environment.setdefault("SPARK3D_TOOLCHAINS_DIR", str(ROOT / "toolchains"))
    return subprocess.run([str(program), "--gtest_brief=1"], env=environment, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
