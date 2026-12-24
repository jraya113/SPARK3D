#!/usr/bin/env python3
"""Checks that CalculiX, which calculates most studies, works in a finished package.

    python scripts/check_solver.py package/SPARK3D           Windows: the ccx.exe in the package
    python3 scripts/check_solver.py                          Linux: the ccx of the system
    python scripts/check_solver.py package/SPARK3D --repeat 1000

It takes a steel beam that is held at one end, and calculates how far a force bends it, how fast it
vibrates, which force buckles it, and how warm it gets. It compares each result with the formula for it.
With --repeat, it does so many times and compares the results with each other. Version 2.21
for Linux sometimes ended as usual with wrong results when it solved the equations on several cores.
SPARK3D therefore always uses one core for that, and so does this check. --solver-threads tries others.
"""

import argparse
import math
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
DENSITY = 7.85e-9                         # t/mm3
CONDUCTIVITY, FILM = 50.0, 0.1            # mW/(mm K), mW/(mm2 K)
HOT, AIR = 100.0, 20.0                    # Degrees Celsius
INERTIA = SIDE**4 / 12.0
NUMBER = re.compile(r"[+-]?\d\.\d+E[+-]\d{2,3}")
ROW = ACROSS + 1

# What each calculation should give, and the largest part that it may be off. The formulas for vibration
# and buckling leave out that a short beam also gives way sideways, which makes both about 1 % lower.
STUDIES = {
    "bending": ("The end of the beam moves {:.4f} mm", FORCE * LENGTH**3 / (3.0 * YOUNG * INERTIA), 0.03),
    "vibration": ("The beam vibrates {:.2f} times per second",
                  1.8751041**2 / (2.0 * math.pi) * math.sqrt(YOUNG * INERTIA / (DENSITY * SIDE**2 * LENGTH**4)), 0.03),
    "buckling": ("The beam buckles at {:.1f} N", math.pi**2 * YOUNG * INERTIA / (4.0 * LENGTH**2), 0.03),
    "heat": ("The end of the beam has {:.4f} degrees",
             AIR + (HOT - AIR) / (1.0 + FILM * LENGTH / CONDUCTIVITY), 0.001),
}


def deck(study):
    """The beam as input for CalculiX."""
    def node(i, j, k):
        return 1 + i * ROW * ROW + j * ROW + k

    heat = study == "heat"
    lines = ["*NODE, NSET=ALL"]
    for i in range(ALONG + 1):
        for j in range(ROW):
            for k in range(ROW):
                lines.append(f"{node(i, j, k)}, {i * LENGTH / ALONG:.6g}, {j * SIDE / ACROSS:.6g}, {k * SIDE / ACROSS:.6g}")
    lines.append(f"*ELEMENT, TYPE={'C3D8' if heat else 'C3D8I'}, ELSET=BEAM")
    number = 0
    for i in range(ALONG):
        for j in range(ACROSS):
            for k in range(ACROSS):
                number += 1
                corners = [node(i + a, j + b, k + c) for c in (0, 1) for a, b in ((0, 0), (1, 0), (1, 1), (0, 1))]
                lines.append(", ".join(map(str, [number, *corners])))
    face = [(j, k) for j in range(ROW) for k in range(ROW)]
    lines += ["*NSET, NSET=HELD", *(f"{node(0, j, k)}," for j, k in face)]
    lines += ["*NSET, NSET=END", *(f"{node(ALONG, j, k)}," for j, k in face)]
    lines += ["*ELSET, ELSET=LAST, GENERATE", f"{number - ACROSS**2 + 1}, {number}"]
    lines += ["*MATERIAL, NAME=STEEL", "*ELASTIC", f"{YOUNG:.6g}, 0.3", "*DENSITY", f"{DENSITY:.6g}",
              "*CONDUCTIVITY", f"{CONDUCTIVITY:.6g}", "*SOLID SECTION, ELSET=BEAM, MATERIAL=STEEL"]
    if heat:
        lines += ["*INITIAL CONDITIONS, TYPE=TEMPERATURE", f"ALL, {AIR:.6g}", "*STEP", "*HEAT TRANSFER, STEADY STATE",
                  "*BOUNDARY", f"HELD, 11, 11, {HOT:.6g}", "*FILM", f"LAST, F4, {AIR:.6g}, {FILM:.6g}",
                  "*NODE PRINT, NSET=ALL", "NT"]
    else:
        lines += ["*BOUNDARY", "HELD, 1, 3", "*STEP"]
        lines += {"bending": ["*STATIC"], "vibration": ["*FREQUENCY", "6"], "buckling": ["*BUCKLE", "6"]}[study]
        if study != "vibration":
            along, force = (3, FORCE) if study == "bending" else (1, 1.0)
            lines += ["*CLOAD", f"END, {along}, {-force / len(face):.10g}"]
        lines += ["*NODE PRINT, NSET=ALL", "U"] if study == "bending" else []
    return "\n".join([*lines, "*END STEP", ""])


def read_rows(text, columns):
    """The numbers of every line that has this many of them and no words, without the count at its start."""
    rows = [list(map(float, NUMBER.findall(line))) for line in text.splitlines() if not re.search("[A-DF-Za-z]", line)]
    return [row for row in rows if len(row) == columns]


def read_results(study, text):
    """The values that are compared, and the one that has a formula."""
    end = ROW**2
    if study == "bending":
        values = [row[2] for row in read_rows(text, 3)]
        return values, -statistics.mean(values[-end:]) if len(values) == (ALONG + 1) * end else None
    if study == "vibration":
        values = [row[2] for row in read_rows(text, 4)][:6]
        return values, values[0] if len(values) == 6 else None
    values = [row[0] for row in read_rows(text, 1)]
    if study == "buckling":
        return values, values[0] if len(values) == 6 else None
    return values, statistics.mean(values[-end:]) if len(values) == (ALONG + 1) * end else None


def find_solver(package):
    if package:
        solver = package / "toolchains" / "calculix" / "ccx.exe"
        return solver if solver.is_file() else None
    found = shutil.which("ccx")
    return Path(found) if found else None


def solve(solver, folder, study, threads, solver_threads):
    results = folder / f"{study}.dat"
    results.unlink(missing_ok=True)
    environment = dict(os.environ, OMP_NUM_THREADS=str(threads), CCX_NPROC_EQUATION_SOLVER=str(solver_threads))
    run = subprocess.run([str(solver), "-i", study], cwd=folder, env=environment, timeout=300,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = results.read_text(errors="replace") if results.is_file() else ""
    values, value = read_results(study, text)
    if run.returncode != 0 or value is None:
        raise SystemExit(f"CalculiX did not finish the study of {study} (exit code {run.returncode}):\n"
                         + run.stdout.decode(errors="replace")[-2000:])
    return values, value


def different(first, second):
    """The largest difference between two results, as a part of the largest value."""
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

    right = True
    with tempfile.TemporaryDirectory() as work:
        for study, (sentence, expected, allowed) in STUDIES.items():
            Path(work, f"{study}.inp").write_text(deck(study), encoding="ascii")
            results = []
            for _ in range(max(1, options.repeat)):
                # Only what differs is kept, with how often it came.
                values, value = solve(solver.resolve(), Path(work), study, options.threads, options.solver_threads)
                for known in results:
                    if different(values, known[0]) < 1e-5:
                        known[2] += 1
                        break
                else:
                    results.append([values, value, 1])
            results.sort(key=lambda known: -known[2])
            usual, value, count = results[0]
            print(f"{sentence.format(value)}, and {expected:.4f} by the formula. {count} of {options.repeat} results agree")
            for other, _, times in results[1:]:
                print(f"  {times} times a result that differs by up to {100 * different(other, usual):.3g} %")
            right = right and abs(value / expected - 1.0) <= allowed and len(results) == 1
    print(f"Calculated with {options.threads} threads, {options.solver_threads} of them for the equations")
    if not right:
        raise SystemExit("CalculiX gives wrong results")
    print("CalculiX works")


if __name__ == "__main__":
    sys.exit(main())
