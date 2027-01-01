#!/usr/bin/env python3
"""Packs the source code of the CalculiX that comes with Spark Designer, and of the program that starts an AppImage.

    python scripts/make_calculix_source.py Spark-Designer-v1.2.3-calculix-source.tar

CalculiX is under the GPL, so whoever gets the program must be able to get its source code from the
same place. The archives are the unchanged ones that scripts/build_calculix.py builds it from, with their
addresses and checksums in tools-manifest.json. The start program of an AppImage holds libfuse, whose LGPL
asks for the same. The tar file is not compressed, because its parts are.
"""

import hashlib
import io
import json
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
README = """Source code of CalculiX {version}
================================

Spark Designer contains the CalculiX solver, in one file with the libraries that it needs: ccx.exe for Windows and
ccx for Linux.

- downloads: the source code of CalculiX, of the libraries in it and of the compiler's runtime libraries
- downloads/appimage: the source code of the small program at the start of the AppImages, unchanged from
  https://github.com/AppImage/type2-runtime, and of libfuse and squashfuse in it. Its own scripts build it
- packaging/calculix: how it is built, and i2ohash.c, which takes the place of one file of SPOOLES
- scripts/build_calculix.py: builds it on Ubuntu 24.04. Move the folder "downloads" into a new folder
  beside this one, and give the name of that folder:

      mkdir ../build && mv downloads ../build && python3 scripts/build_calculix.py ../build

  For Linux, add "--system linux".

License: GNU General Public License, version 2. The libraries have licenses of their own, see
packaging/calculix/THIRD_PARTY_NOTICES.md and THIRD_PARTY_NOTICES-linux.md.
"""
RECIPE = ("packaging/calculix/CMakeLists.txt", "packaging/calculix/mingw-w64.cmake", "packaging/calculix/i2ohash.c",
          "packaging/calculix/THIRD_PARTY_NOTICES.md", "packaging/calculix/THIRD_PARTY_NOTICES-linux.md",
          "packaging/linux/appimage-runtime.txt", "scripts/build_calculix.py", "tools-manifest.json")


def sources(tools):
    """The name, address and checksum of every archive."""
    calculix = tools["calculix"]
    for folder, entries in (("", calculix["windowsBuild"]["sources"]), ("", calculix["linuxBuild"]["sources"]),
                            ("appimage/", tools["appimage"]["sources"])):
        for source in entries:
            yield folder + source["name"], source["url"], source["sha256"]


def download(url, checksum):
    with urllib.request.urlopen(url, timeout=300) as answer:
        data = answer.read()
    if hashlib.sha256(data).hexdigest() != checksum:
        raise SystemExit(f"{url} is not the file that tools-manifest.json names")
    return data


def recipe(root=ROOT):
    """The files that say how it is built. Git gives them Windows line endings on Windows, which the archive leaves out."""
    return [(name, (root / name).read_bytes().replace(b"\r\n", b"\n")) for name in RECIPE]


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
    tools = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]
    pack(sys.argv[1], [("README.txt", README.format(version=tools["calculix"]["version"]).encode()),
                       *recipe(),
                       *((f"downloads/{name}", download(url, checksum)) for name, url, checksum in sources(tools))])
    print(f"{sys.argv[1]}: {Path(sys.argv[1]).stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
