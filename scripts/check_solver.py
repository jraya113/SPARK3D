#!/usr/bin/env python3
"""Checks that CalculiX, which calculates most studies, works in a finished package.

    python scripts/check_solver.py package/SPARK3D           Windows: the ccx.exe in the package
    python3 scripts/check_solver.py                          Linux: the ccx of the system
    python scripts/check_solver.py package/SPARK3D --repeat 1000

It solves a beam that is held at one end and bent at the other, and compares the result with the formula
for it. With --repeat, it solves the beam many times and compares the results with each other. Version
2.21 for Linux sometimes ended as usual with wrong results when it solved the equations on several cores.
SPARK3D therefore always uses one core for that, and so does this check. --solver-threads tries others.
"""

import argparse
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

LENGTH, SIDE = 200.0, 20.0                # mm
ALONG, ACROSS = 40, 8                     # Elements
YOUNG, FORCE = 210000.0, 1000.0           # MPa, N
EXPECTED = FORCE * LENGTH**3 / (3.0 * YOUNG * SIDE**4 / 12.0)
NUMBER = re.compile(r"[+-]?\d\.\d+E[+-]\d{2,3}")


def deck():
    """The beam as input for CalculiX."""
    row = ACROSS + 1

    def node(i, j, k):
        return 1 + i * row * row + j * row + k

    lines = ["*NODE, NSET=ALL"]
    for i in range(ALONG + 1):
        for j in range(row):
            for k in range(row):
                lines.append(f"{node(i, j, k)}, {i * LENGTH / ALONG:.6g}, {j * SIDE / ACROSS:.6g}, {k * SIDE / ACROSS:.6g}")
    lines.append("*ELEMENT, TYPE=C3D8I, ELSET=BEAM")
    number = 0
    for i in range(ALONG):
        for j in range(ACROSS):
            for k in range(ACROSS):
                number += 1
                corners = [node(i + a, j + b, k + c) for c in (0, 1) for a, b in ((0, 0), (1, 0), (1, 1), (0, 1))]
                lines.append(", ".join(map(str, [number, *corners])))
    face = [(j, k) for j in range(row) for k in range(row)]
    lines += ["*NSET, NSET=HELD", *(f"{node(0, j, k)}," for j, k in face)]
    lines += ["*NSET, NSET=END", *(f"{node(ALONG, j, k)}," for j, k in face)]
    lines += ["*MATERIAL, NAME=STEEL", "*ELASTIC", f"{YOUNG:.6g}, 0.3", "*SOLID SECTION, ELSET=BEAM, MATERIAL=STEEL",
              "*BOUNDARY", "HELD, 1, 3", "*STEP", "*STATIC", "*CLOAD"]
    lines.append(f"END, 3, {-FORCE / len(face):.10g}")
    lines += ["*NODE PRINT, NSET=ALL", "U", "*END STEP", ""]
    return "\n".join(lines)


def read_movements(text):
    """How far each node moves down, in the order of the nodes."""
    rows = [NUMBER.findall(line) for line in text.splitlines()]
    return [float(row[2]) for row in rows if len(row) == 3]


def find_solver(package):
    if package:
        solver = package / "toolchains" / "calculix" / "ccx.exe"
        return solver if solver.is_file() else None
    found = shutil.which("ccx")
    return Path(found) if found else None


def solve(solver, folder, threads, solver_threads):
    results = folder / "beam.dat"
    results.unlink(missing_ok=True)
    environment = dict(os.environ, OMP_NUM_THREADS=str(threads), CCX_NPROC_EQUATION_SOLVER=str(solver_threads))
    run = subprocess.run([str(solver), "-i", "beam"], cwd=folder, env=environment, timeout=300,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    movements = read_movements(results.read_text(errors="replace")) if results.is_file() else []
    if run.returncode != 0 or len(movements) != (ALONG + 1) * (ACROSS + 1)**2:
        raise SystemExit(f"CalculiX did not solve the beam (exit code {run.returncode}):\n"
                         + run.stdout.decode(errors="replace")[-2000:])
    return movements


def different(first, second):
    """The largest difference between two results, as a part of the largest movement."""
    return max(abs(a - b) for a, b in zip(first, second)) / max(map(abs, second))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("package", type=Path, nargs="?")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--threads", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--solver-threads", type=int, default=1)
    options = parser.parse_args()
    solver = find_solver(options.package)
    if not solver:
        raise SystemExit(f"CalculiX is missing in {options.package or 'the PATH of this computer'}")

    end = (ACROSS + 1)**2
    results = []
    with tempfile.TemporaryDirectory() as work:
        Path(work, "beam.inp").write_text(deck(), encoding="ascii")
        for _ in range(max(1, options.repeat)):
            # Only what differs is kept, with how often it came.
            found = solve(solver.resolve(), Path(work), options.threads, options.solver_threads)
            for known in results:
                if different(found, known[0]) < 1e-5:
                    known[1] += 1
                    break
            else:
                results.append([found, 1])
    results.sort(key=lambda known: -known[1])
    usual, count = results[0]
    down = -statistics.mean(usual[-end:])
    print(f"The end of the beam moves {down:.4f} mm, and {EXPECTED:.4f} mm by the formula")
    print(f"{count} of {options.repeat} results agree, with {options.threads} threads, "
          f"{options.solver_threads} of them for the equations")
    for other, times in results[1:]:
        print(f"  {times} times a result that differs by up to {100 * different(other, usual):.3g} %")
    if abs(down / EXPECTED - 1.0) > 0.03 or len(results) > 1:
        raise SystemExit("CalculiX gives wrong results")
    print("CalculiX works")


if __name__ == "__main__":
    sys.exit(main())
