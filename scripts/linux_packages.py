"""The packages of Spark Designer and its sister programs for Linux. scripts/make_installer.py uses this file.

    .deb            Debian, Ubuntu, Linux Mint. Needs the package dpkg-dev
    .rpm            Fedora, openSUSE, Red Hat and its relatives. Needs the package rpm
    .pkg.tar.zst    Arch and its relatives. Needs libarchive-tools and zstd
    .AppImage       One file that starts without installing. Needs squashfs-tools, patchelf and the tool
                    "appimage" of scripts/setup_tools.sh

All of them hold the same files. All can be made on Ubuntu.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PACKAGING = ROOT / "packaging"
HOMEPAGE = "https://github.com/jraya113/SPARK3D"

# A program finds these only while it runs, so nothing in its files names them.
LOADED_LATER = ("libGL.so.1", "libEGL.so.1")

# Which package of Arch has a library. The other systems find that out by themselves.
ARCH_PACKAGES = {
    "libGL.so.1": "libglvnd", "libEGL.so.1": "libglvnd", "libGLX.so.0": "libglvnd", "libOpenGL.so.0": "libglvnd",
    "libICE.so.6": "libice", "libSM.so.6": "libsm", "libX11.so.6": "libx11", "libX11-xcb.so.1": "libx11",
    "libgcc_s.so.1": "gcc-libs", "libgomp.so.1": "gcc-libs", "libstdc++.so.6": "gcc-libs",
    "libxkbcommon.so.0": "libxkbcommon", "libxkbcommon-x11.so.0": "libxkbcommon-x11",
    "libxcb-cursor.so.0": "xcb-util-cursor", "libxcb-icccm.so.4": "xcb-util-wm", "libxcb-image.so.0": "xcb-util-image",
    "libxcb-keysyms.so.1": "xcb-util-keysyms", "libxcb-render-util.so.0": "xcb-util-renderutil",
} | {f"libxcb{part}": "libxcb" for part in (
    ".so.1", "-glx.so.0", "-randr.so.0", "-render.so.0", "-shape.so.0", "-shm.so.0", "-sync.so.1", "-xfixes.so.0",
    "-xinput.so.0", "-xkb.so.1")} | {name: "glibc" for name in (
        "ld-linux-x86-64.so.2", "libc.so.6", "libdl.so.2", "libm.so.6", "libmvec.so.1", "libpthread.so.0", "librt.so.1")}


def is_program(path):
    with open(path, "rb") as file:
        return file.read(4) == b"\x7fELF"


def programs_in(folder):
    """The programs and libraries below a folder. The AppImage of KiCad brings what it needs itself."""
    return [p for p in sorted(folder.rglob("*"))
            if p.is_file() and not p.is_symlink() and p.suffix != ".AppImage" and is_program(p)]


def extra_packages(folder):
    """What no library asks for: an AppImage inside, which is KiCad, starts with the help of fuse3. The package has
    this name in all of these systems."""
    return ["fuse3"] if any(folder.rglob("*.AppImage")) else []


def read_needs(headers):
    """The libraries that `objdump -p` lists for a program, each with the versions that it asks for."""
    needs = {name: set() for name in re.findall(r"^ +NEEDED +(\S+)$", headers, re.M)}
    for name, block in re.findall(r"^ +required from (\S+):\n((?:^ +0x.*\n)+)", headers + "\n", re.M):
        needs.setdefault(name, set()).update(line.split()[-1] for line in block.splitlines())
    return needs


def system_libraries(folder):
    """The libraries that the app needs from the system, each with the newest version of each kind it asks for."""
    inside = {path.name for path in folder.rglob("*")}
    needs = {name: set() for name in LOADED_LATER}
    for program in programs_in(folder):
        headers = subprocess.run(["objdump", "-p", str(program)], check=True, capture_output=True, text=True).stdout
        for name, versions in read_needs(headers).items():
            needs.setdefault(name, set()).update(versions)
    return {name: newest(versions) for name, versions in sorted(needs.items()) if name not in inside}


def newest(versions):
    """Of versions such as GLIBC_2.38 and GLIBC_2.4, the newest of each kind."""
    found = {}
    for version in versions:
        kind, _, number = version.rpartition("_")
        numbers = tuple(int(part) for part in number.split(".")) if re.fullmatch(r"[\d.]+", number) else ()
        if numbers and numbers > found.get(kind, ((), ""))[0]:
            found[kind] = (numbers, version)
    return sorted(version for _, version in found.values())


def add(app, root, source, target, name=None):
    (root / target).mkdir(parents=True, exist_ok=True)
    shutil.copy(app.folder / source, root / target / (name or Path(source).name))


def size_of(root):
    return sum(f.stat().st_size for f in root.rglob("*") if f.is_file() and not f.is_symlink())


def link_old_places(app, root):
    """Services that start the server of a vault and the settings of AI programs name the old folder. It stays a folder
    with links in it, because packages cannot put a link where a folder was."""
    old = root / "opt" / app.replaces / "bin"
    old.mkdir(parents=True)
    for program in sorted((root / "opt" / app.package / "bin").glob(f"{app.replaces}-*")):
        (old / program.name).symlink_to(f"../../{app.package}/bin/{program.name}")


def lay_out(app, folder, root):
    """Puts the app, its menu entry, its file types and its icon where every Linux looks for them."""
    shutil.copytree(folder, root / "opt" / app.package, symlinks=True)
    add(app, root, f"linux/{app.package}.desktop", "usr/share/applications")
    if app.mime:
        add(app, root, f"linux/{app.mime}", "usr/share/mime/packages", f"{app.package}.xml")
    add(app, root, f"{app.icon}.svg", "usr/share/icons/hicolor/scalable/apps", f"{app.package}.svg")
    documents = root / "usr/share/doc" / app.package
    documents.mkdir(parents=True)
    shutil.copy(ROOT / "THIRD_PARTY_NOTICES.md", documents)
    (documents / "copyright").write_text(
        f"{app.name} is licensed under the GNU General Public License, version 3 only.\n"
        f"Its text is in /opt/{app.package}/LICENSE.\n"
        f"The licenses of the libraries inside are in /opt/{app.package}/licenses.\n")
    (root / "usr/bin").mkdir()
    (root / "usr/bin" / app.package).symlink_to(f"/opt/{app.package}/bin/{app.program}")
    if app.replaces:  # Other programs may still start it by its old name.
        (root / "usr/bin" / app.replaces).symlink_to(app.package)
        link_old_places(app, root)
    for path in [root, *root.rglob("*")]:
        if not path.is_symlink():
            path.chmod(0o755 if path.is_dir() or path.stat().st_mode & 0o100 else 0o644)


def tilde_version(version):
    """With "~", Debian and rpm put 1.2.3-review.1 before 1.2.3."""
    return version.replace("-", "~", 1)


def arch_version(version):
    """Arch allows no "-", and puts letters right after a number before that number."""
    return version.replace("-", "", 1)


# ---- Debian ----

def tidy_packages(packages):
    """A few packages of Ubuntu name a version that only their own build fills in. Any version will do."""
    names = [re.sub(r" \([^)]*\$\{[^)]*\)", "", name.strip()) for name in packages.split(",")]
    return ", ".join(dict.fromkeys(names))


def debian_packages(root, package):
    """The Debian packages whose libraries the app needs. Libraries inside the package don't count."""
    programs = programs_in(root / "opt" / package)
    folders = sorted({str(p.parent) for p in programs})
    with tempfile.TemporaryDirectory() as work:
        Path(work, "debian").mkdir()
        Path(work, "debian/control").write_text(f"Source: {package}\n\nPackage: {package}\nArchitecture: amd64\n")
        found = subprocess.run(
            ["dpkg-shlibdeps", "-O", "--ignore-missing-info", *(f"-l{f}" for f in folders),
             *(f"-e{p}" for p in programs)],
            cwd=work, check=True, stdout=subprocess.PIPE, text=True).stdout
    return tidy_packages(re.search(r"^shlibs:Depends=(.+)$", found, re.M).group(1))


def make_deb(app, root, output, version):
    size = size_of(root)
    (root / "DEBIAN").mkdir(mode=0o755)  # dpkg-shlibdeps looks for it to find the top of the package.
    needs = ", ".join([debian_packages(root, app.package), "libgl1", "libegl1", *extra_packages(root)])
    (root / "DEBIAN/control").write_text(
        f"Package: {app.package}\n"
        f"Version: {tilde_version(version)}\n"
        "Architecture: amd64\n"
        "Maintainer: Spark Designer contributors\n"
        + (f"Conflicts: {app.replaces}\nReplaces: {app.replaces}\nProvides: {app.replaces}\n" if app.replaces else "") +
        f"Installed-Size: {size // 1024}\n"
        f"Depends: {needs}\n"
        f"Section: {app.section}\n"
        "Priority: optional\n"
        f"Homepage: {app.homepage}\n"
        f"Description: {app.summary}\n{app.description}")
    # xz can be opened by every version of Debian. Root owns the files, not whoever builds this.
    subprocess.run(["dpkg-deb", "-Zxz", "--root-owner-group", "--build", str(root), str(output)], check=True)


# ---- Fedora, openSUSE, Red Hat ----

def rpm_needs(libraries):
    """Libraries by name, because the packages that hold them have other names in Fedora than in openSUSE."""
    needs = []
    for name, versions in libraries.items():
        # The loader of programs has its own form, and comes with the C library anyway.
        if name.startswith("ld-linux"):
            continue
        needs += [f"{name}({version})(64bit)" for version in versions] or [f"{name}()(64bit)"]
    return needs


def rpm_spec(app, version, needs, files):
    lines = [
        "%global debug_package %{nil}",
        "%global __os_install_post %{nil}",  # Leaves the files as they are.
        "%global _build_id_links none",
        "%global source_date_epoch_from_changelog 0",
        "%define _binary_payload w19T0.zstdio",
        f"Name: {app.package}",
        f"Version: {tilde_version(version)}",
        "Release: 1",
        f"Summary: {app.summary}",
        "License: GPL-3.0-only",
        f"URL: {app.homepage}",
        "AutoReqProv: no",  # It would offer the libraries inside the package to other programs.
        *([f"Obsoletes: {app.replaces}", f"Provides: {app.replaces} = {tilde_version(version)}"] if app.replaces else []),
        *(f"Requires: {need}" for need in needs),
        "%description",
        *(line.strip() for line in app.description.splitlines()),
        "%files",
        "%defattr(-,root,root,-)",
        *files,
    ]
    return "\n".join(lines) + "\n"


def make_rpm(app, root, output, version):
    files = [f"/opt/{app.package}"]  # With everything in it
    if app.replaces:
        files.append(f"/opt/{app.replaces}")
    files += sorted(f"/{p.relative_to(root)}" for p in (root / "usr").rglob("*") if p.is_symlink() or p.is_file())
    needs = rpm_needs(system_libraries(root / "opt" / app.package)) + extra_packages(root)
    with tempfile.TemporaryDirectory() as work:
        spec = Path(work, f"{app.package}.spec")
        spec.write_text(rpm_spec(app, version, needs, files), encoding="utf-8")
        # The name of this computer stays out of the package.
        definitions = {"_topdir": work, "_rpmdir": f"{work}/out", "_buildhost": "localhost", "_rpmfilename": "package.rpm"}
        subprocess.run(["rpmbuild", "-bb", "--quiet", "--target", "x86_64", "--buildroot", str(root),
                        *(part for name, value in definitions.items() for part in ("--define", f"{name} {value}")),
                        str(spec)], check=True)
        shutil.copyfile(Path(work, "out", "package.rpm"), output)


# ---- Arch ----

def arch_needs(libraries):
    unknown = [name for name in libraries if name not in ARCH_PACKAGES]
    if unknown:
        raise SystemExit(f"Say in ARCH_PACKAGES which package of Arch has {', '.join(unknown)}")
    return sorted({ARCH_PACKAGES[name] for name in libraries})


def make_arch(app, root, output, version):
    size = size_of(root)
    needs = arch_needs(system_libraries(root / "opt" / app.package)) + extra_packages(root)
    date = os.environ.get("SOURCE_DATE_EPOCH") or str(int(output.parent.stat().st_mtime))
    (root / ".PKGINFO").write_text("\n".join([
        f"pkgname = {app.package}",
        f"pkgbase = {app.package}",
        f"pkgver = {arch_version(version)}-1",
        f"pkgdesc = {app.summary}",
        f"url = {app.homepage}",
        f"builddate = {date}",
        "packager = Spark Designer contributors",
        f"size = {size}",
        "arch = x86_64",
        "license = GPL-3.0-only",
        *(f"{word} = {app.replaces}" for word in ("conflict", "provides", "replaces") if app.replaces),
        *(f"depend = {need}" for need in needs)]) + "\n")
    names = [".PKGINFO", *sorted(p.name for p in root.iterdir() if not p.name.startswith("."))]
    owner = ["--uid", "0", "--gid", "0", "--uname", "root", "--gname", "root"]
    # The list of all files with their checksums, which pacman checks an installed package with.
    subprocess.run(["bsdtar", *owner, "-czf", ".MTREE", "--format=mtree",
                    "--options=!all,use-set,type,uid,gid,mode,time,size,sha256,link", *names], cwd=root, check=True)
    with open(output, "wb") as file:
        tar = subprocess.Popen(["bsdtar", *owner, "-cf", "-", "--format=pax", ".MTREE", *names], cwd=root,
                               stdout=subprocess.PIPE)
        subprocess.run(["zstd", "-q", "-19", "-T0", "-c"], stdin=tar.stdout, stdout=file, check=True)
        if tar.wait() != 0:
            raise SystemExit("bsdtar could not pack the files")


# ---- AppImage ----

def checked(path, checksum):
    """What scripts/setup_tools.sh stored. Only the file that tools-manifest.json names gets into a package."""
    if not path.is_file():
        raise SystemExit(f"{path} is missing. Run scripts/setup_tools.sh --tools appimage")
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != checksum:
        raise SystemExit(f"{path} is not the file that tools-manifest.json names")
    return data


def add_libraries(tool, folder, inside):
    """Puts in the libraries that Qt needs and that some systems don't have. The other packages ask the system for them."""
    licenses = inside / "licenses/appimage-libraries"
    licenses.mkdir(parents=True)
    for library in tool["libraries"]:
        package = folder / "libraries" / Path(library["url"]).name
        checked(package, library["sha256"])
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["dpkg-deb", "-x", str(package), work], check=True)
            for link in Path(work, "usr/lib/x86_64-linux-gnu").glob("*.so.?"):
                target = inside / "lib" / link.name
                shutil.copyfile(link, target)
                target.chmod(0o755)
                # They need each other, and look for that in the system only.
                subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", str(target)], check=True)
            name = package.name.split("_")[0]
            shutil.copyfile(Path(work, "usr/share/doc", name, "copyright"), licenses / f"{name}.txt")


# Not a link to the program: Qt takes the name that a program was started by for its place, and the start program of the
# AppImage passes on its own. The app then would not find the programs and files beside it.
APP_RUN = """#!/bin/sh
folder="${{APPDIR:-$(dirname "$(readlink -f "$0")")}}"
exec "$folder/bin/{program}" "$@"
"""


def make_appimage(app, root, output, version):
    tool = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["appimage"]
    platform = tool["platforms"]["linux-x64"]
    folder = ROOT / "toolchains" / platform["expectedSubdir"]
    runtime = checked(folder / platform["verifyFile"], platform["checksum"]["value"])
    inside = root / "opt" / app.package
    shutil.move(root / "usr/share", inside / "share")  # So that the app can add itself to the menu from here.
    menu = (inside / "share/applications" / f"{app.package}.desktop").read_text(encoding="utf-8")
    menu = re.sub(r"^Exec=/usr/bin/", "Exec=", menu, flags=re.M)
    # Tools that show AppImages in a list look for these three at the top.
    (inside / f"{app.package}.desktop").write_text(f"{menu}X-AppImage-Version={version}\n", encoding="utf-8")
    shutil.copy(app.folder / f"{app.icon}.svg", inside / f"{app.package}.svg")
    (inside / ".DirIcon").symlink_to(f"{app.package}.svg")
    (inside / "AppRun").write_text(APP_RUN.format(program=app.program))
    (inside / "AppRun").chmod(0o755)
    shutil.copy(PACKAGING / "linux/appimage-runtime.txt", inside / "licenses")
    add_libraries(tool, folder, inside)
    with tempfile.TemporaryDirectory() as work:
        packed = Path(work, "files")
        subprocess.run(["mksquashfs", str(inside), str(packed), "-quiet", "-no-progress", "-all-root", "-comp", "zstd",
                        "-Xcompression-level", "19", "-b", "1M", "-no-xattrs"], check=True)
        with open(output, "wb") as file, open(packed, "rb") as files:
            file.write(runtime)
            shutil.copyfileobj(files, file)
    output.chmod(0o755)


KINDS = {".deb": make_deb, ".rpm": make_rpm, ".pkg.tar.zst": make_arch, ".AppImage": make_appimage}


def make_linux(app, folder, output, version):
    """Makes the package that the ending of the output names."""
    make = next((make for ending, make in KINDS.items() if output.name.endswith(ending)), None)
    if not make:
        raise SystemExit(f"{output.name} must end in {', '.join(KINDS)}")
    with tempfile.TemporaryDirectory() as work:
        root = Path(work, "root")
        lay_out(app, folder, root)
        make(app, root, output, version)
