#!/usr/bin/env python3
"""Fails when the source code or a finished package holds someone's personal details.

    python scripts/check_personal_info.py source           the files and commits of this repository
    python scripts/check_personal_info.py package PATH...  folders, archives (zip, apk, ipa, tar.gz)
                                                           and installers (setup.exe, deb, rpm, pkg.tar.zst, AppImage)

It looks for home folders, because their name is usually the name of a person, and for debug files,
which are full of the paths of the computer that built them. In the source it also looks for e-mail
addresses and for notes inside pictures, such as the place where a photo was taken.

SPARK3D_PRIVATE_WORDS may hold more words to look for, one per line. They are never printed.
"""

import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

# Home folders that belong to nobody: GitHub's build computers, the ones that build Qt, and
# placeholders in documentation.
SHARED_HOMES = {"runner", "runneradmin", "qt", "public", "default", "shared", "user", "username", "you"}

HOME = re.compile(rb"(?:\b[A-Za-z]:[\\/]{1,2}Users[\\/]{1,2}|(?<![\w.-])/(?:home|Users)/)([A-Za-z0-9][\w .-]{0,63})", re.I)
# In a compiled file, only a name with a folder behind it is a path. The rest is chance.
HOME_IN_BINARY = re.compile(HOME.pattern + rb"[\\/]", re.I)

EMAIL = re.compile(rb"[A-Za-z0-9][\w.+-]*@(?:[A-Za-z0-9-]+\.)+[A-Za-z]{2,}")
SHARED_EMAILS = re.compile(
    rb"(?:noreply@(?:github|anthropic)\.com|git@github\.com|.*@users\.noreply\.github\.com"
    rb"|.*@(?:.*\.)?example\.(?:com|org|net)|.*\.(?:png|jpe?g|svg|qml))", re.I)

DEBUG_FILES = re.compile(r"\.(?:pdb|ilk|debug)$|\.dSYM(?:/|$)", re.I)
ARCHIVES = (".zip", ".apk", ".aab", ".ipa", ".jar")
TAR_ARCHIVES = (".tar", ".tar.gz", ".tgz", ".tar.xz")
# KiCad as its project publishes it, with a checksum in tools-manifest.json. The folders named in it are those of its
# own authors, who made the 3D models, and one of its files is a zip archive with a password. The same goes for the
# libraries of other makers.
FROM_OTHERS = re.compile(r"(?:^|/)toolchains/kicad(?:-libraries)?/")
PROGRAMS = {"SparkDesigner.exe", "SparkBuild.exe", "SparkVault.exe"}  # An installer without one of them was not opened right.


def private_words():
    words = [w.strip() for w in os.environ.get("SPARK3D_PRIVATE_WORDS", "").splitlines()]
    return [re.compile(rb"(?<![A-Za-z0-9])" + re.escape(w.encode()) + rb"(?![A-Za-z0-9])", re.I)
            for w in words if w]


def is_shared_home(name):
    # A path in running text can be followed by more words, so compare the first one.
    return re.split(rb"[ .]", name)[0].decode().lower() in SHARED_HOMES


def check_text(data, words, binary=False):
    """Yields what is wrong with the bytes, without repeating the personal detail itself."""
    texts = [data]
    if b"\0" in data:
        texts.append(data.replace(b"\0", b""))  # Windows programs keep text as UTF-16.
    pattern = HOME_IN_BINARY if binary else HOME
    if any(not is_shared_home(m.group(1)) for text in texts for m in pattern.finditer(text)):
        yield "holds the path of someone's home folder"
    if any(word.search(text) for text in texts for word in words):
        yield "holds a word from the private list"


def check_picture(data):
    chunks = set()
    if data.startswith(b"\x89PNG\r\n\x1a\n"):
        at = 8
        while at + 8 <= len(data):
            chunks.add(data[at + 4:at + 8])
            at += 12 + int.from_bytes(data[at:at + 4], "big")
    if chunks & {b"tEXt", b"zTXt", b"iTXt", b"eXIf"} or (data.startswith(b"\xff\xd8") and b"Exif\0\0" in data):
        yield "is a picture with notes inside, which can name a person or a place"


def check_emails(data):
    if any(not SHARED_EMAILS.fullmatch(m.group()) for m in EMAIL.finditer(data)):
        yield "holds an e-mail address"


def check_source(root):
    words = private_words()

    def git(*args):
        return subprocess.run(["git", "-C", str(root), *args], check=True, stdout=subprocess.PIPE).stdout

    for name in filter(None, git("ls-files", "-z").split(b"\0")):
        name = name.decode()
        path = Path(root, name)
        if not path.is_file():  # A submodule.
            continue
        data = path.read_bytes()
        for problem in (*check_text(name.encode(), words), *check_text(data, words, b"\0" in data),
                        *check_emails(data), *check_picture(data)):
            yield name, problem

    # Commits are as public as the files. GitHub gives everyone a private address to commit with.
    for commit in filter(None, git("log", "-z", "--format=%H %an <%ae> %cn <%ce>%n%B").split(b"\0")):
        commit_id, _, text = commit.partition(b" ")
        for problem in (*check_text(text, words), *check_emails(text)):
            yield f"commit {commit_id.decode()[:10]}", problem


def check_member(name, data, words):
    if FROM_OTHERS.search(name):
        if any(word.search(text) for text in (data, data.replace(b"\0", b"")) for word in words):
            yield name, "holds a word from the private list"
        return
    if DEBUG_FILES.search(name):
        yield name, "is a debug file"
        return
    for problem in (*check_text(name.encode(), words), *check_text(data, words, binary=True)):
        yield name, problem
    if name.lower().endswith(ARCHIVES):
        yield from check_zip(name, io.BytesIO(data), words)


def check_zip(name, file, words):
    with zipfile.ZipFile(file) as archive:
        for entry in archive.infolist():
            if not entry.is_dir():
                yield from check_member(f"{name}/{entry.filename}", archive.read(entry), words)


def check_tar(name, archive, words):
    for entry in archive:
        # A tar file also records who owned each file.
        if entry.uname and entry.uname.lower() not in SHARED_HOMES | {"root"}:
            yield f"{name}/{entry.name}", "records the user name of its owner"
        if entry.isfile():
            yield from check_member(f"{name}/{entry.name}", archive.extractfile(entry).read(), words)


def check_deb(path, words):
    """A Debian package is an old "ar" archive: a mark, then a header of 60 bytes before each file."""
    with open(path, "rb") as file:
        if file.read(8) != b"!<arch>\n":
            raise SystemExit(f"{path} is not a Debian package")
        parts = 0
        while header := file.read(60):
            name = header[:16].decode().strip().rstrip("/")
            size = int(header[48:58])
            if ".tar" in name:
                parts += 1
                with tempfile.TemporaryFile() as part:
                    part.write(file.read(size))
                    part.seek(0)
                    with tarfile.open(fileobj=part) as archive:
                        yield from check_tar(path.name, archive, words)
            else:
                file.seek(size, os.SEEK_CUR)
            file.seek(size % 2, os.SEEK_CUR)
        if parts != 2:
            raise SystemExit(f"{path} must hold two archives, the files and what describes them")


def unpack(path, folder):
    """Unpacks a package of Fedora or Arch, or an AppImage."""
    if path.name.endswith(".AppImage"):
        with open(path, "rb") as file:
            header = file.read(64)
        # The files follow the start program, whose own header says where it ends.
        start, size, count = (int.from_bytes(header[at:at + length], "little") for at, length in ((40, 8), (58, 2), (60, 2)))
        command = ["unsquashfs", "-q", "-n", "-f", "-o", str(start + size * count), "-d", folder, str(path)]
    else:
        command = ["bsdtar", "-xf", str(path), "-C", folder]
    if not shutil.which(command[0]):
        raise SystemExit(f"{command[0]} was not found. Install squashfs-tools and libarchive-tools, to look into {path}")
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)


def check_linux(path, words):
    if path.name.endswith(".rpm"):
        # The text about the package stands before its files, which are packed with zstd.
        data = path.read_bytes()
        for problem in check_text(data[:data.find(b"\x28\xb5\x2f\xfd")], words, binary=True):
            yield path.name, problem
    if path.name.endswith(".zst"):
        entries = subprocess.run(["bsdtar", "-tvf", str(path)], check=True, capture_output=True, text=True).stdout
        for owner in {line.split()[2] for line in entries.splitlines()} - {"root"}:
            yield path.name, f"records the user name of an owner, {len(owner)} letters long"
    with tempfile.TemporaryDirectory() as folder:
        unpack(path, folder)
        files = [p for p in sorted(Path(folder).rglob("*")) if p.is_file() and not p.is_symlink()]
        if not files:
            raise SystemExit(f"{path} is empty")
        for file in files:
            yield from check_member(f"{path.name}/{file.relative_to(folder).as_posix()}", file.read_bytes(), words)


def check_setup(path, words):
    """7-Zip can open the installers of NSIS."""
    if not shutil.which("7z"):
        raise SystemExit("7z was not found. Install 7-Zip and add its folder to PATH, to look into an installer")
    for problem in check_text(path.read_bytes(), words, binary=True):
        yield path.name, problem
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run(["7z", "x", "-y", f"-o{folder}", str(path)], check=True, stdout=subprocess.DEVNULL)
        files = [p for p in sorted(Path(folder).rglob("*")) if p.is_file()]
        if not any(p.name in PROGRAMS for p in files):
            raise SystemExit(f"{path} has none of the programs inside: {', '.join(sorted(PROGRAMS))}")
        for file in files:
            yield from check_member(f"{path.name}/{file.relative_to(folder).as_posix()}", file.read_bytes(), words)


def check_package(path):
    words = private_words()
    path = Path(path)
    if path.is_dir():
        files = [p for p in sorted(path.rglob("*")) if p.is_file() and not p.is_symlink()]
        if not files:
            raise SystemExit(f"{path} is empty")
        for file in files:
            yield from check_member(file.relative_to(path).as_posix(), file.read_bytes(), words)
    elif path.name.lower().endswith(ARCHIVES):
        yield from check_zip(path.name, path, words)
    elif path.name.lower().endswith(TAR_ARCHIVES):
        with tarfile.open(path) as archive:
            yield from check_tar(path.name, archive, words)
    elif path.name.lower().endswith(".deb"):
        yield from check_deb(path, words)
    elif path.name.endswith((".rpm", ".pkg.tar.zst", ".AppImage")):
        yield from check_linux(path, words)
    elif path.name.lower().endswith("-setup.exe"):
        yield from check_setup(path, words)
    else:
        raise SystemExit(f"Don't know how to look inside {path}")


def main(arguments):
    if arguments == ["source"]:
        problems = list(check_source(Path(__file__).resolve().parent.parent))
    elif len(arguments) > 1 and arguments[0] == "package":
        problems = [problem for path in arguments[1:] for problem in check_package(path)]
    else:
        raise SystemExit(__doc__)
    for name, problem in problems:
        print(f"{name}: {problem}")
    if problems:
        print(f"::error::Found personal details in {len(problems)} places. See scripts/check_personal_info.py")
        return 1
    print("No personal details found")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
