#!/usr/bin/env python3
"""Searches for damaged files that crash a file reader of SPARK3D.

Needs a build with the preset linux-clang-asan. Each reader gets the same time, several of them at once.
What the search learns stays in the folder, so the next one goes on from there.

    python3 scripts/search_damaged_files.py build/linux-clang-asan --seconds 60
    python3 scripts/search_damaged_files.py build/linux-clang-asan --readers dxf pdf --seconds 600

Repeat a file that it found:

    build/linux-clang-asan/tests/spark3d_damage_search --reader=dxf <file>
"""

import argparse
import concurrent.futures
import os
import pathlib
import re
import shutil
import subprocess
import sys

# A file that takes longer than this, or fills more memory, counts as found.
LONGEST_SECONDS = 25
MOST_MEGABYTES = 3000


def search(program, reader, folder, seconds):
    """Returns the found files and the last lines of the output."""
    found = folder / "found" / reader
    learned = folder / "learned" / reader
    found.mkdir(parents=True, exist_ok=True)
    learned.mkdir(parents=True, exist_ok=True)
    before = set(found.iterdir())
    work = folder / "work" / reader  # The file that is being read is in here.
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    log = folder / f"{reader}.log"
    with open(log, "w", encoding="utf-8", errors="replace") as out:
        result = subprocess.run(
            [program, f"--reader={reader}", f"-max_total_time={seconds}", f"-timeout={LONGEST_SECONDS}",
             f"-rss_limit_mb={MOST_MEGABYTES}", "-max_len=200000", "-print_final_stats=1",
             f"-artifact_prefix={found}{os.sep}", str(learned), str(folder / "samples" / reader)],
            stdout=out, stderr=subprocess.STDOUT, check=False,
            env={**os.environ, "TMPDIR": str(work)})
    text = log.read_text(encoding="utf-8", errors="replace")
    runs = re.search(r"number_of_executed_units: (\d+)", text)
    new = sorted(set(found.iterdir()) - before)
    if result.returncode != 0 and not new:  # A full stack ends the program before it can save the file.
        for file in work.glob("*/damaged*"):
            new.append(pathlib.Path(shutil.copy(file, found / f"end{result.returncode}-{file.parent.name}{file.suffix}")))
    shutil.rmtree(work, ignore_errors=True)
    summary = re.findall(r"^SUMMARY: .*|^.*runtime error: .*|^.*terminate called.*|^\s+what\(\).*", text, re.MULTILINE)
    return reader, result.returncode, int(runs.group(1)) if runs else 0, new, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build", type=pathlib.Path, help="folder of the build")
    parser.add_argument("--readers", nargs="*", help="only these readers")
    parser.add_argument("--seconds", type=int, default=60, help="time for each reader")
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1), help="readers at the same time")
    arguments = parser.parse_args()

    program = arguments.build.resolve() / "tests" / "spark3d_damage_search"
    if not program.exists():
        sys.exit(f"{program} is missing. Build it with: cmake --build --preset linux-clang-asan")
    # Libraries keep some memory until the end, and Open CASCADE handles a refused request for too much memory.
    os.environ.setdefault("ASAN_OPTIONS", "detect_leaks=0:allocator_may_return_null=1")
    folder = arguments.build.resolve() / "damaged_files"
    samples = folder / "samples"
    samples.mkdir(parents=True, exist_ok=True)
    subprocess.run([program, f"--samples={samples}"], check=True, stdout=subprocess.DEVNULL)
    known = sorted(p.name for p in samples.iterdir())
    readers = arguments.readers or known
    if unknown := set(readers) - set(known):
        sys.exit(f"No such reader: {', '.join(sorted(unknown))}. There are: {', '.join(known)}")

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
        for job in concurrent.futures.as_completed(
                [pool.submit(search, program, r, folder, arguments.seconds) for r in readers]):
            reader, code, runs, new, summary = job.result()
            print(f"{reader}: {runs} files, {'fine' if code == 0 else 'FAILED'}", flush=True)
            failed += code != 0
            for line in dict.fromkeys(summary):
                print(f"    {line.strip()[:300]}")
            for file in new:
                print(f"    {file}")
    print(f"{failed} of {len(readers)} readers failed. Logs and found files are in {folder}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
