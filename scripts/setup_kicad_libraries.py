#!/usr/bin/env python3
"""Gets the libraries of other makers that come with SPARK3D beside KiCad's own.

    python scripts/setup_kicad_libraries.py toolchains [--verify-only]

scripts/setup_tools calls it. The archives are those of the makers, with their addresses and checksums in
tools-manifest.json. Only symbols, footprints and 3D models are unpacked. In the footprints, a path that only holds
after an installation by KiCad's own manager for add-ons gets the variable that SPARK3D gives KiCad.
"""

import argparse
import hashlib
import json
import shutil
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parent.parent
KEPT = ("symbols", "footprints", "3dmodels")
MARK = "version.txt"


def members(archive):
    """The path and the bytes of every file in a .zip or .tar.gz archive."""
    if zipfile.is_zipfile(archive):
        with zipfile.ZipFile(archive) as files:
            for entry in files.infolist():
                if not entry.is_dir():
                    yield entry.filename, files.read(entry)
        return
    with tarfile.open(archive) as files:
        for entry in files:
            if entry.isfile():
                yield entry.name, files.extractfile(entry).read()


def place(name, skipped):
    """Where a file goes, or nothing for one that is not needed."""
    parts = PurePosixPath(name).parts[skipped:]
    if len(parts) < 2 or parts[0] not in KEPT or any(part == ".." or part.startswith((".", "/")) or ":" in part for part in parts):
        return None
    return Path(*parts)


def unpack(archive, folder, library):
    for name, data in members(archive):
        path = place(name, library.get("topFolders", 0))
        if path is None:
            continue
        if path.suffix == ".kicad_mod":
            for old, new in library.get("paths", {}).items():
                data = data.replace(old.encode(), new.encode())
        target = folder / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    # Last, so that a folder with it is complete.
    (folder / MARK).write_text(library["version"] + "\n", encoding="utf-8", newline="\n")


def download(library, folder):
    file = folder / library["archiveName"]
    if not file.is_file():
        folder.mkdir(parents=True, exist_ok=True)
        print(f"  [DOWNLOAD] {library['url']}")
        part = file.with_name(file.name + ".part")
        with urllib.request.urlopen(library["url"], timeout=300) as answer, open(part, "wb") as out:
            shutil.copyfileobj(answer, out)
        part.replace(file)
    if hashlib.sha256(file.read_bytes()).hexdigest() != library["sha256"]:
        raise SystemExit(f"{file} is not the file that tools-manifest.json names. Delete it and try again")
    return file


def is_ready(folder, library):
    mark = folder / MARK
    return mark.is_file() and mark.read_text(encoding="utf-8").strip() == library["version"]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("toolchains", type=Path)
    parser.add_argument("--verify-only", action="store_true")
    options = parser.parse_args()
    libraries = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["kicad-libraries"]["libraries"]
    missing = 0
    for library in libraries:
        folder = options.toolchains / "kicad-libraries" / library["name"]
        if is_ready(folder, library):
            print(f"  [OK] Found {folder}")
        elif options.verify_only:
            print(f"  [MISSING] Libraries {library['name']} {library['version']} not found in {folder}")
            missing += 1
        else:
            archive = download(library, options.toolchains / "_downloads")
            if folder.is_dir():
                shutil.rmtree(folder)  # An older version
            unpack(archive, folder, library)
            print(f"  [OK] Libraries {library['name']} {library['version']} ready in {folder}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
