#!/usr/bin/env python3
"""Builds ccx.exe, the CalculiX solver that comes with SPARK3D for Windows, from its source code.

    python3 scripts/build_calculix.py ~/calculix-build

Runs on Ubuntu 24.04, also in WSL, with these packages:

    sudo apt-get install cmake ninja-build gcc-mingw-w64-x86-64-posix gfortran-mingw-w64-x86-64-posix

It downloads the unchanged sources that tools-manifest.json names, builds them with
packaging/calculix/CMakeLists.txt, checks what is in the program, and packs it with its licenses. The
same packages always give the same zip file, byte for byte, so its checksum can stand in the manifest.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RECIPE = ROOT / "packaging" / "calculix"
# The Fortran compiler writes the paths of the source files into the program. Always building in this folder
# keeps the folders of a personal computer out of it, and gives the same program everywhere.
WORK = Path("/tmp/spark3d-calculix")
COMPILER = "x86_64-w64-mingw32-gfortran-posix"
OBJDUMP = "x86_64-w64-mingw32-objdump"
COMPILER_PACKAGES = ("gcc-mingw-w64-x86-64-posix", "gfortran-mingw-w64-x86-64-posix", "mingw-w64-x86-64-dev")

# The files of the MinGW-w64 runtime that come from Cephes, the math functions of Stephen L. Moshier. He
# never wrote down a license for them, so they stay out of the program.
CEPHES = ("cbrt", "cbrtf", "cbrtl", "cephes_emath", "coshl", "erfl", "hypotl", "lgamma", "lgammaf", "lgammal",
          "sinhl", "tanhl", "tgamma", "tgammaf", "tgammal")
# Windows brings these along.
SYSTEM_LIBRARIES = {"KERNEL32.dll", "msvcrt.dll"}

LICENSES = {
    "GPL-2.0.txt": ("CALCULIX", "src/gpl-2.0.txt"),
    "ARPACK-NG.txt": ("ARPACK", "COPYING"),
    "LAPACK-3.12.1.txt": ("LAPACK", "LICENSE"),
    "SPOOLES.html": ("SPOOLES", "spooles.2.2.html"),
    "GCC-RUNTIME.txt": (None, "/usr/share/doc/gcc-mingw-w64-base/copyright"),
    "MINGW-W64-RUNTIME.txt": (None, "/usr/share/doc/mingw-w64-common/copyright"),
    "GPL-3.0.txt": (None, "/usr/share/common-licenses/GPL-3"),
    "LGPL-2.1.txt": (None, "/usr/share/common-licenses/LGPL-2.1"),
}


def fetch(source, folder):
    """Downloads a source archive, unless it is there already, and checks it."""
    path = folder / source["name"]
    if not path.is_file():
        print(f"Downloading {source['url']}", flush=True)
        with urllib.request.urlopen(source["url"], timeout=300) as answer, open(f"{path}.part", "wb") as file:
            shutil.copyfileobj(answer, file)
        os.replace(f"{path}.part", path)
    if hashlib.sha256(path.read_bytes()).hexdigest() != source["sha256"]:
        raise SystemExit(f"{path} is not the file that tools-manifest.json names. Delete it to download it again.")
    return path


def extract(archive, folder, inside):
    """Unpacks an archive into a new folder and returns the folder of the source code in it."""
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    with tarfile.open(archive) as file:
        file.extractall(folder, filter="data")
    return folder / inside


def runtime_parts(link_map):
    """The object files of the compiler's libraries that are in the program, by library."""
    parts = {}
    for library, member in re.findall(r"^/\S*/(lib[\w+-]+)\.a\(([^)]+)\)", link_map, re.MULTILINE):
        parts.setdefault(library, set()).add(member)
    return parts


def cephes_parts(link_map):
    """The parts of the program that come from Cephes. It should have none."""
    members = set().union(*runtime_parts(link_map).values(), set())
    names = {re.sub(r"^.*_a-|\.o(bj)?$", "", member) for member in members}
    return sorted(names & set(CEPHES))


def needed_libraries(headers):
    return set(re.findall(r"DLL Name: (\S+)", headers))


def check(program, link_map):
    if re.search(rb"/(home|root|mnt|Users)/", program.read_bytes()):
        raise SystemExit("The program contains the path of a folder of this computer")
    if not runtime_parts(link_map).get("libmingwex"):
        raise SystemExit("ccx.map does not list the parts of the runtime, so nobody knows what is in the program")
    if found := cephes_parts(link_map):
        raise SystemExit(f"The program contains Cephes functions: {', '.join(found)}")
    headers = subprocess.run([OBJDUMP, "-p", str(program)], check=True, capture_output=True, text=True).stdout
    if extra := needed_libraries(headers) - SYSTEM_LIBRARIES:
        raise SystemExit(f"The program needs libraries that Windows does not have: {', '.join(sorted(extra))}")


def pack(output, files):
    """Writes a zip file that does not depend on the time or the user of this computer."""
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, data)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path, help="for the downloads and the result, outside of this repository")
    options = parser.parse_args()
    folder = options.folder.resolve()
    if folder.is_relative_to(ROOT):
        raise SystemExit("Choose a folder outside of the repository")
    if not shutil.which(COMPILER):
        raise SystemExit(f"{COMPILER} is missing. See --help for the packages.")

    build = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["calculix"]["windowsBuild"]
    for package in COMPILER_PACKAGES:
        found = subprocess.run(["dpkg-query", "-W", "-f=${Version}", package], capture_output=True, text=True).stdout
        if found != (wanted := build["compiler"][package]):
            print(f"Note: {package} is {found or 'missing'}, not {wanted}. The zip file will have another checksum.")

    downloads, work = folder / "downloads", WORK / "build"
    downloads.mkdir(parents=True, exist_ok=True)
    if WORK.exists():
        shutil.rmtree(WORK)
    sources = {source["part"]: extract(fetch(source, downloads), WORK / "source" / source["part"], source["folder"])
               for source in build["sources"] if "folder" in source}
    environment = dict(os.environ, SOURCE_DATE_EPOCH=str(build["date"]), LC_ALL="C", TZ="UTC")
    subprocess.run(["cmake", "-S", str(RECIPE), "-B", str(work), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                    f"-DCMAKE_TOOLCHAIN_FILE={RECIPE / 'mingw-w64.cmake'}",
                    *(f"-D{part}_SOURCE={path}" for part, path in sources.items())], check=True, env=environment)
    subprocess.run(["cmake", "--build", str(work)], check=True, env=environment)
    program = work / "ccx.exe"
    check(program, (work / "ccx.map").read_text(encoding="utf-8", errors="replace"))

    top = Path(build["archiveName"]).stem
    files = {f"{top}/bin/ccx.exe": program.read_bytes(),
             f"{top}/doc/THIRD_PARTY_NOTICES.md": (RECIPE / "THIRD_PARTY_NOTICES.md").read_bytes()}
    for name, (part, path) in LICENSES.items():
        files[f"{top}/doc/licenses/{name}"] = (sources[part] / path if part else Path(path)).read_bytes()
    output = folder / build["archiveName"]
    pack(output, files)
    print(f"{output}\nsha256 {hashlib.sha256(output.read_bytes()).hexdigest()}\nsize {output.stat().st_size}")


if __name__ == "__main__":
    sys.exit(main())
