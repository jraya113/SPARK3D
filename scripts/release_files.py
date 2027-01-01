#!/usr/bin/env python3
"""Gives the files of a release names that say which computer they are for.

    python scripts/release_files.py v1.2.3 Spark-Designer-v1.2.3-windows-x64-setup.exe Spark-Designer-v1.2.3-linux-x64.deb

Prints one line for each file: its path, "#", and its label. `gh release upload` takes these lines as they
are, and GitHub then shows the label in the list of files. The labels come from the table in
packaging/release-notes.md, so a new kind of file only needs a row there. A file without a row is an error.
"""

import argparse
import re
import sys
from pathlib import Path

NOTES = Path(__file__).resolve().parent.parent / "packaging" / "release-notes.md"
COLUMNS = 5  # Program, system, processor, kind, file


def labels(notes, tag):
    """The label of each file name in the table."""
    found = {}
    for line in notes.splitlines():
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if not line.startswith("|") or len(cells) != COLUMNS:
            continue
        name = re.fullmatch(r"`(.+)`", cells[-1])
        if name:
            # Like the table: what it is, then for which system and processor.
            program, system, processor, kind = cells[:-1]
            found[name.group(1).replace("{TAG}", tag)] = f"{program} for {system} | {processor} | {kind}"
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("tag")
    parser.add_argument("files", type=Path, nargs="+")
    options = parser.parse_args()
    known = labels(NOTES.read_text(encoding="utf-8"), options.tag)
    unknown = [file.name for file in options.files if file.name not in known]
    if unknown:
        raise SystemExit(f"Add a row to the table in packaging/release-notes.md for: {', '.join(unknown)}")
    sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    for file in options.files:
        print(f"{file}#{known[file.name]}")


if __name__ == "__main__":
    main()
