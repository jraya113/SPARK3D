#!/usr/bin/env python3
"""Packs the source code of the CalculiX that comes with SPARK3D for Windows.

    python scripts/make_calculix_source.py SPARK3D-v1.2.3-calculix-source.tar

CalculiX is under the GPL, so whoever gets the program must be able to get its source code from the
same place. The files are the unchanged ones that the maker of the Windows build used, with their
addresses and checksums in tools-manifest.json. The tar file is not compressed, because its parts are.
"""

import hashlib
import io
import json
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
README = """Source code of CalculiX {version} for Windows
============================================

SPARK3D for Windows contains ccx.exe, the CalculiX solver, and the libraries that it needs. They are
the unchanged files of {url}

- src/downloads: the source code of CalculiX and of the libraries inside it
- src/x64/patches: what the maker of the Windows build, Cesare Guardino, changed
- src/build.sh and src/doc/BuildInstructions.txt: how it is built
- gcc-4.8.2.tar.gz: the source code of the compiler's runtime libraries

License: GNU General Public License, version 2, in the file LICENSE. The libraries have licenses of
their own, see src/doc/THIRD_PARTY_NOTICES.md.
"""


def sources(manifest):
    """The name, address and checksum of every file."""
    listed = manifest["sources"]
    for name, checksum in listed["files"].items():
        yield name, listed["baseUrl"] + name, checksum
    for archive in listed["archives"]:
        yield archive["archiveName"], archive["url"], archive["sha256"]


def download(url, checksum):
    with urllib.request.urlopen(url, timeout=300) as answer:
        data = answer.read()
    if hashlib.sha256(data).hexdigest() != checksum:
        raise SystemExit(f"{url} is not the file that tools-manifest.json names")
    return data


def pack(output, files):
    """Writes a tar file without the user name or the time of this computer."""
    top = Path(output).name.removesuffix(".tar")
    with tarfile.open(output, "w") as archive:
        for name, data in files:
            entry = tarfile.TarInfo(f"{top}/{name}")
            entry.size = len(data)
            entry.mode = 0o755 if name.endswith(".sh") else 0o644
            archive.addfile(entry, io.BytesIO(data))


def main():
    if len(sys.argv) != 2 or not sys.argv[1].endswith(".tar"):
        raise SystemExit(__doc__)
    tool = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["calculix"]
    windows = tool["platforms"]["windows-x64"]
    readme = README.format(version=tool["version"], url=windows["url"])
    pack(sys.argv[1], [("README.txt", readme.encode()),
                       *((name, download(url, checksum)) for name, url, checksum in sources(windows))])
    print(f"{sys.argv[1]}: {Path(sys.argv[1]).stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
