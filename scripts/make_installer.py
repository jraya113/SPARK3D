#!/usr/bin/env python3
"""Makes an installer from the folder that `cmake --install` filled.

    python scripts/make_installer.py windows package/SparkDesigner Spark-Designer-setup.exe --tag v1.2.3 --runtime 14.50
    python scripts/make_installer.py linux package/SparkDesigner Spark-Designer.deb --tag v1.2.3

On Linux, the ending of the last file says which package it makes: .deb, .rpm, .pkg.tar.zst or .AppImage.

With --app spark-vault, the folder is `cmake --install --component SparkVault` and the installer is
the one of Spark Vault, the program of its own.

Windows needs NSIS (`scripts/setup_tools.ps1 -Tools nsis`). scripts/linux_packages.py says what Linux needs.
Without --tag, the installer is marked as a development version.
"""

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from dataclasses import dataclass
from pathlib import Path, PureWindowsPath

from linux_packages import HOMEPAGE, make_linux

ROOT = Path(__file__).resolve().parent.parent
PACKAGING = ROOT / "packaging"


@dataclass(frozen=True)
class App:
    """What is different in the installers of the programs. The files are in `folder`, and Spark Build, which has a
    repository of its own, adds itself to APPS."""
    package: str  # Also the command on Linux, the folder in /opt, and the name of the icon
    name: str
    program: str
    icon: str
    side_picture: str
    script: str
    mime: str
    section: str
    summary: str
    description: str
    replaces: str = ""  # The package that it was before
    folder: Path = PACKAGING
    homepage: str = HOMEPAGE


APPS = {
    "spark-designer": App(
        "spark-designer", "Spark Designer", "SparkDesigner", "app-icon", "setup-side.bmp", "setup.nsi", "spark-designer-mime.xml",
        "graphics", "3D design, simulation and drawings",
        " Spark Designer models parts, sheet metal and assemblies, draws them on paper,\n"
        " tests them in simulations and makes pictures of them.\n", "spark3d"),
    "spark-vault": App(
        "spark-vault", "Spark Vault", "SparkVault", "vault-icon", "vault-setup-side.bmp", "vault-setup.nsi", "",
        "utils", "Vault for designs and work instructions",
        " Spark Vault keeps files with every version, shows who works on what, and\n"
        " opens them in their programs.\n"),
}


def project_version():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    return re.search(r"^ *VERSION +(\d+\.\d+\.\d+) *$", text, re.M).group(1)


def version_of(tag):
    if not re.fullmatch(r"v\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?", tag):
        raise SystemExit("The tag must look like v1.2.3 or v1.2.3-review.1")
    return tag[1:]


def windows_file_version(version):
    """Windows wants four numbers. The last one is the number of the review version."""
    number, _, extra = version.partition("-")
    review = re.search(r"(\d+)$", extra)
    return f"{number}.{min(int(review.group(1)), 65535) if review else 0}"


def nsis_text(text):
    return text.replace("$", "$$").replace('"', '$\\"')


def uninstall_list(folder):
    """NSIS commands that delete the files and folders of the package, and nothing else."""
    lines = []
    folders = []
    for path in sorted(Path(folder).rglob("*")):
        name = nsis_text(str(PureWindowsPath(path.relative_to(folder))))
        if path.is_dir():
            folders.append(f'RMDir "$INSTDIR\\{name}"')
        else:
            lines.append(f'Delete "$INSTDIR\\{name}"')
    if not lines:
        raise SystemExit(f"{folder} is empty")
    return "\n".join(lines + folders[::-1]) + "\n"


def runtime_minor(runtime):
    """The app needs a Visual C++ runtime that is at least as new as its compiler."""
    match = re.match(r"14\.(\d+)(\.|$)", runtime or "")
    if not match:
        raise SystemExit("--runtime must be the version of the MSVC tools, such as 14.50 ($VCToolsVersion)")
    return match.group(1)


def kilobytes(folder):
    return sum(f.stat().st_size for f in folder.rglob("*") if f.is_file()) // 1024


def make_windows(app, folder, output, version, runtime, makensis):
    kicad = folder / "toolchains" / "kicad"
    libraries = folder / "toolchains" / "kicad-libraries"
    kicad_size = kilobytes(kicad) + kilobytes(libraries)
    with tempfile.TemporaryDirectory() as work:
        files = Path(work, "uninstall.nsh")
        files.write_text(uninstall_list(folder), encoding="utf-8-sig")
        definitions = {
            "VERSION": version,
            "FILE_VERSION": windows_file_version(version),
            "SOURCE": folder,
            "OUTPUT": output,
            "ICON": app.folder / f"{app.icon}.ico",
            "SIDE_PICTURE": app.folder / "windows" / app.side_picture,
            "UNINSTALL_LIST": files,
            "SIZE_KB": kilobytes(folder) - kicad_size,
            "RUNTIME_MINOR": runtime_minor(runtime),
        }
        if kicad.is_dir():
            definitions |= {"WITH_KICAD": 1, "KICAD_KB": kicad_size}
            if libraries.is_dir():
                definitions["WITH_KICAD_LIBRARIES"] = 1
        subprocess.run([*makensis, "-V2", "-WX", "-INPUTCHARSET", "UTF8",
                        *(f"-D{name}={value}" for name, value in definitions.items()),
                        str(app.folder / "windows" / app.script)], check=True)


def check_release(folder, tag):
    """The program says which version it is, and an update looks for a newer one than that."""
    programs = [p for p in (folder / "SparkDesigner.exe", folder / "bin" / "SparkDesigner") if p.is_file()]
    if not any(tag.encode() in program.read_bytes() for program in programs):
        raise SystemExit(f"The program in {folder} was not built as {tag}. Configure it with -DSPARK3D_RELEASE={tag} and build it again")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("system", choices=["windows", "linux"])
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--app", choices=APPS, default="spark-designer")
    parser.add_argument("--tag", default="")
    parser.add_argument("--runtime", default=os.environ.get("VCToolsVersion"))
    parser.add_argument("--makensis", nargs="+", default=["makensis"])
    options = parser.parse_args()
    version = version_of(options.tag or f"v{project_version()}-dev")
    folder, output = options.folder.resolve(), options.output.resolve()
    if options.tag and options.app == "spark-designer":
        check_release(folder, options.tag)
    if options.system == "windows":
        # Windows does not start a program by a relative path with forward slashes.
        program = Path(options.makensis[0])
        makensis = [str(program.resolve()) if program.is_file() else options.makensis[0], *options.makensis[1:]]
        make_windows(APPS[options.app], folder, output, version, options.runtime, makensis)
    else:
        make_linux(APPS[options.app], folder, output, version)
    print(f"{output.name}: {output.stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
