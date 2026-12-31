#!/usr/bin/env python3
"""Makes an installer from the folder that `cmake --install` filled.

    python scripts/make_installer.py windows package/SPARK3D SPARK3D-setup.exe --tag v1.2.3 --runtime 14.50
    python scripts/make_installer.py linux package/SPARK3D SPARK3D.deb --tag v1.2.3

With --app spark-vault, the folder is `cmake --install --component SparkVault` and the installer is
the one of Spark Vault, the program of its own.

Windows needs NSIS (`scripts/setup_tools.ps1 -Tools nsis`), Linux needs the package dpkg-dev.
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

ROOT = Path(__file__).resolve().parent.parent
PACKAGING = ROOT / "packaging"


@dataclass(frozen=True)
class App:
    """What is different in the installers of the two programs. The files are in /packaging."""
    package: str  # Also the command on Linux, the folder in /opt, and the name of the icon
    name: str
    program: str
    icon: str
    side_picture: str
    script: str
    mime: str
    needs: str  # What dpkg-shlibdeps cannot see
    section: str
    summary: str
    description: str


APPS = {
    "spark3d": App(
        # CalculiX is a program of its own that the app starts.
        "spark3d", "SPARK3D", "SPARK3D", "app-icon", "setup-side.bmp", "setup.nsi", "spark3d-mime.xml",
        "libgl1, libegl1, calculix-ccx", "graphics", "3D design, simulation and drawings",
        " SPARK3D models parts, sheet metal and assemblies, draws them on paper,\n"
        " tests them in simulations and makes pictures of them.\n"),
    "spark-vault": App(
        "spark-vault", "Spark Vault", "SparkVault", "vault-icon", "vault-setup-side.bmp", "vault-setup.nsi", "",
        "libgl1, libegl1", "utils", "Vault for the files of SPARK3D and Instructor",
        " Spark Vault keeps files with every version, shows who works on what, and\n"
        " opens them in SPARK3D or Instructor.\n"),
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


def debian_version(version):
    """With "~", Debian puts 1.2.3-review.1 before 1.2.3."""
    return version.replace("-", "~", 1)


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


def make_windows(app, folder, output, version, runtime, makensis):
    size = sum(f.stat().st_size for f in folder.rglob("*") if f.is_file())
    with tempfile.TemporaryDirectory() as work:
        files = Path(work, "uninstall.nsh")
        files.write_text(uninstall_list(folder), encoding="utf-8-sig")
        definitions = {
            "VERSION": version,
            "FILE_VERSION": windows_file_version(version),
            "SOURCE": folder,
            "OUTPUT": output,
            "ICON": PACKAGING / f"{app.icon}.ico",
            "SIDE_PICTURE": PACKAGING / "windows" / app.side_picture,
            "UNINSTALL_LIST": files,
            "SIZE_KB": size // 1024,
            "RUNTIME_MINOR": runtime_minor(runtime),
        }
        subprocess.run([*makensis, "-V2", "-WX", "-INPUTCHARSET", "UTF8",
                        *(f"-D{name}={value}" for name, value in definitions.items()),
                        str(PACKAGING / "windows" / app.script)], check=True)


def is_program(path):
    with open(path, "rb") as file:
        return file.read(4) == b"\x7fELF"


def tidy_packages(packages):
    """A few packages of Ubuntu name a version that only their own build fills in. Any version will do."""
    names = [re.sub(r" \([^)]*\$\{[^)]*\)", "", name.strip()) for name in packages.split(",")]
    return ", ".join(dict.fromkeys(names))


def system_packages(root, package):
    """The Debian packages whose libraries the app needs. Libraries inside the package don't count."""
    app = root / "opt" / package
    programs = [p for p in sorted(app.rglob("*")) if p.is_file() and not p.is_symlink() and is_program(p)]
    folders = sorted({str(p.parent) for p in programs})
    with tempfile.TemporaryDirectory() as work:
        Path(work, "debian").mkdir()
        Path(work, "debian/control").write_text(f"Source: {package}\n\nPackage: {package}\nArchitecture: amd64\n")
        found = subprocess.run(
            ["dpkg-shlibdeps", "-O", "--ignore-missing-info", *(f"-l{f}" for f in folders),
             *(f"-e{p}" for p in programs)],
            cwd=work, check=True, stdout=subprocess.PIPE, text=True).stdout
    return tidy_packages(re.search(r"^shlibs:Depends=(.+)$", found, re.M).group(1))


def make_linux(app, folder, output, version):
    with tempfile.TemporaryDirectory() as work:
        root = Path(work, "root")
        shutil.copytree(folder, root / "opt" / app.package, symlinks=True)

        def add(source, target, name=None):
            (root / target).mkdir(parents=True, exist_ok=True)
            shutil.copy(PACKAGING / source, root / target / (name or Path(source).name))

        add(f"linux/{app.package}.desktop", "usr/share/applications")
        if app.mime:
            add(f"linux/{app.mime}", "usr/share/mime/packages", f"{app.package}.xml")
        add(f"{app.icon}.svg", "usr/share/icons/hicolor/scalable/apps", f"{app.package}.svg")
        documents = root / "usr/share/doc" / app.package
        documents.mkdir(parents=True)
        shutil.copy(ROOT / "THIRD_PARTY_NOTICES.md", documents)
        (documents / "copyright").write_text(
            f"{app.name} is licensed under the GNU General Public License, version 3 only.\n"
            "On Debian and Ubuntu its text is in /usr/share/common-licenses/GPL-3.\n"
            f"The licenses of the libraries inside are in /opt/{app.package}/licenses.\n")
        (root / "usr/bin").mkdir()
        (root / "usr/bin" / app.package).symlink_to(f"/opt/{app.package}/bin/{app.program}")

        for path in [root, *root.rglob("*")]:
            if not path.is_symlink():
                path.chmod(0o755 if path.is_dir() or path.stat().st_mode & 0o100 else 0o644)
        size = sum(f.stat().st_size for f in root.rglob("*") if f.is_file() and not f.is_symlink())
        (root / "DEBIAN").mkdir(mode=0o755) # dpkg-shlibdeps looks for it to find the top of the package.
        # A program finds these only while it runs, so dpkg-shlibdeps cannot see them.
        needs = f"{system_packages(root, app.package)}, {app.needs}"
        (root / "DEBIAN/control").write_text(
            f"Package: {app.package}\n"
            f"Version: {debian_version(version)}\n"
            "Architecture: amd64\n"
            "Maintainer: SPARK3D contributors\n"
            f"Installed-Size: {size // 1024}\n"
            f"Depends: {needs}\n"
            f"Section: {app.section}\n"
            "Priority: optional\n"
            f"Description: {app.summary}\n{app.description}")
        # xz can be opened by every version of Debian. Root owns the files, not whoever builds this.
        subprocess.run(["dpkg-deb", "-Zxz", "--root-owner-group", "--build", str(root), str(output)], check=True)


def check_release(folder, tag):
    """The program says which version it is, and an update looks for a newer one than that."""
    programs = [p for p in (folder / "SPARK3D.exe", folder / "bin" / "SPARK3D") if p.is_file()]
    if not any(tag.encode() in program.read_bytes() for program in programs):
        raise SystemExit(f"The program in {folder} was not built as {tag}. Configure it with -DSPARK3D_RELEASE={tag} and build it again")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("system", choices=["windows", "linux"])
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--app", choices=APPS, default="spark3d")
    parser.add_argument("--tag", default="")
    parser.add_argument("--runtime", default=os.environ.get("VCToolsVersion"))
    parser.add_argument("--makensis", nargs="+", default=["makensis"])
    options = parser.parse_args()
    version = version_of(options.tag or f"v{project_version()}-dev")
    folder, output = options.folder.resolve(), options.output.resolve()
    if options.tag and options.app == "spark3d":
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
