#!/usr/bin/env python3
"""Packs the source code of the KiCad that comes with Spark Designer.

    python scripts/make_kicad_source.py Spark-Designer-v1.2.3-kicad-source.tar

KiCad is under the GPL, so whoever gets the program must be able to get its source code from the same place. The
archives are the unchanged ones of the KiCad project, with their addresses and checksums in tools-manifest.json. The
tar file is not compressed, because its parts are.
"""

import json
import sys
from pathlib import Path

from make_calculix_source import ROOT, download, pack

README = """Source code of KiCad {version}
============================

Spark Designer contains the finished programs of KiCad, as the KiCad project publishes them. This archive holds:

- kicad-{version}.tar.gz: the source code
- kicad-win-builder.tar.gz: what the KiCad project builds and packs the programs for Windows with
- kicad-appimage.tar.gz: the same for Linux

The two builders name the libraries that they take from vcpkg and from Debian, and get their source code from there.
License: GNU General Public License, version 3 or later. You don't need any of this to use Spark Designer.
"""


def main():
    if len(sys.argv) != 2 or not sys.argv[1].endswith(".tar"):
        raise SystemExit(__doc__)
    kicad = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["kicad"]
    pack(sys.argv[1], [("README.txt", README.format(version=kicad["version"]).encode()),
                       ("licenses.txt", (ROOT / "packaging/kicad/README.txt").read_bytes().replace(b"\r\n", b"\n")),
                       *((source["name"], download(source["url"], source["sha256"])) for source in kicad["sources"])])
    print(f"{sys.argv[1]}: {Path(sys.argv[1]).stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
