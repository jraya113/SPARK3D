#!/usr/bin/env python3
"""Collects the license texts of the libraries inside cadmpeg, which SPARK3D brings along.

Needs cargo and the source of the version in tools-manifest.json:

    git clone --branch v0.7.15 https://github.com/cadmpeg/cadmpeg
    python scripts/make_cadmpeg_notices.py cadmpeg packaging/cadmpeg/THIRD_PARTY_LICENSES.txt
"""

import json
import re
import subprocess
import sys
from pathlib import Path

PLATFORMS = ["x86_64-pc-windows-msvc", "x86_64-unknown-linux-gnu"]
EMAIL = re.compile(r"\s*<[^<>\s]+@[^<>\s]+>")  # The names of the authors stay, their addresses do not.
LICENSE_FILE = re.compile(r"(licen[sc]e|copying|notice|unlicense|copyright)", re.IGNORECASE)


def libraries(source: Path, platform: str) -> dict:
    """The packages that end up in the program, by name and version."""
    text = subprocess.run(["cargo", "metadata", "--format-version", "1", "--locked", "--filter-platform", platform],
                          cwd=source, check=True, capture_output=True, encoding="utf-8").stdout
    data = json.loads(text)
    packages = {p["id"]: p for p in data["packages"]}
    needs = {n["id"]: [d["pkg"] for d in n["deps"] if any(k["kind"] is None for k in d["dep_kinds"])]
             for n in data["resolve"]["nodes"]}
    open_ids = [i for i, p in packages.items() if p["name"] == "cadmpeg"]
    seen = set()
    while open_ids:
        package = open_ids.pop()
        if package not in seen:
            seen.add(package)
            open_ids += needs[package]
    return {(packages[i]["name"], packages[i]["version"]): packages[i] for i in seen if packages[i]["source"]}


def main() -> int:
    source, output = Path(sys.argv[1]), Path(sys.argv[2])
    found = {}
    for platform in PLATFORMS:
        found |= libraries(source, platform)
    users = {}  # The packages that have each text
    for (name, version), package in sorted(found.items()):
        folder = Path(package["manifest_path"]).parent
        texts = [f for f in folder.iterdir() if LICENSE_FILE.match(f.name)]
        files = sorted(f for text in texts for f in ([text] if text.is_file() else text.iterdir()) if f.is_file())
        if not files:
            print(f"ERROR: {name} {version} has no license text", file=sys.stderr)
            return 1
        for file in files:
            text = "\n".join(line.rstrip() for line in file.read_text(encoding="utf-8", errors="replace").splitlines()).strip()
            users.setdefault(EMAIL.sub("", text), []).append(f"{name} {version}")
    parts = ["Libraries inside cadmpeg, the program that reads parts of SolidWorks and Inventor for SPARK3D.\n"]
    parts += [f"{name} {version}: {package['license']}" for (name, version), package in sorted(found.items())]
    for text, names in users.items():
        parts.append("\n" + "=" * 78 + "\n" + ", ".join(dict.fromkeys(names)) + "\n" + "-" * 78 + "\n" + text)
    output.write_text("\n".join(parts) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(found)} libraries, {len(users)} texts")
    return 0


if __name__ == "__main__":
    sys.exit(main())
