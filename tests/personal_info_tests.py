"""Tests scripts/check_personal_info.py. The samples are put together here, so that this file passes it."""

import importlib.util
import io
import os
import shutil
import subprocess
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

SCRIPT = Path(__file__).resolve().parent.parent / "scripts" / "check_personal_info.py"
spec = importlib.util.spec_from_file_location("check_personal_info", SCRIPT)
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

WINDOWS_HOME = "C:\\" + "Users\\ann.sample"
LINUX_HOME = "/ho" + "me/ann"
EMAIL = "ann" + "@" + "sample.net"


class PackageTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def problems(self, name, data):
        app = self.folder / "app"
        app.mkdir(exist_ok=True)
        (app / name).write_bytes(data)
        return list(check.check_package(app))

    def test_finds_home_folders_in_programs(self):
        for text in (WINDOWS_HOME + "\\x.cpp", WINDOWS_HOME.replace("\\", "/") + "/x.cpp",
                     WINDOWS_HOME.replace("\\", "\\\\") + "\\\\x.cpp", LINUX_HOME + "/x.cpp"):
            for encoding in ("ascii", "utf-16-le"):
                with self.subTest(text=text, encoding=encoding):
                    data = b"\x01\0\0" + text.encode(encoding) + b"\0\0\x02"
                    self.assertEqual(len(self.problems("app.dll", data)), 1)

    def test_accepts_build_computers_and_web_addresses(self):
        for text in ("/home/runner/work/x.cpp", "C:\\Users\\runneradmin\\x", "/Users/qt/work/x",
                     "https://sample.net" + LINUX_HOME + "/x", "D:/a/SPARK3D/x.cpp"):
            with self.subTest(text=text):
                self.assertEqual(self.problems("app.dll", b"\0" + text.encode() + b"\0"), [])

    def test_rejects_debug_files(self):
        self.assertEqual(self.problems("plugin.pdb", b""), [("plugin.pdb", "is a debug file")])

    def test_the_files_of_kicad_may_name_folders_of_its_authors(self):
        folder = self.folder / "package/toolchains/kicad"
        libraries = self.folder / "package/toolchains/kicad-libraries"
        folder.mkdir(parents=True)
        libraries.mkdir()
        (libraries / "other.step").write_text(LINUX_HOME + "/other")
        (folder / "part.step").write_text(LINUX_HOME + "/part")
        (folder / "test.zip").write_bytes(b"no archive")
        self.assertEqual(list(check.check_package(self.folder / "package")), [])
        with mock.patch.dict("os.environ", {"SPARK3D_PRIVATE_WORDS": "part"}):
            self.assertEqual(len(list(check.check_package(self.folder / "package"))), 1)

    def test_looks_inside_archives(self):
        inner = io.BytesIO()
        with zipfile.ZipFile(inner, "w") as archive:
            archive.writestr("lib/app.so", LINUX_HOME + "/x.cpp")
        for name in ("app.zip", "app.apk", "app.ipa"):
            with zipfile.ZipFile(self.folder / name, "w") as archive:
                archive.writestr("inner.jar", inner.getvalue())
            self.assertEqual([p[0] for p in check.check_package(self.folder / name)],
                             [f"{name}/inner.jar/lib/app.so"])

    def test_reads_tar_files_and_their_owners(self):
        path = self.folder / "app.tar.gz"
        with tarfile.open(path, "w:gz") as archive:
            for owner, data in (("runner", b"fine"), ("ann", b"fine"), ("runner", LINUX_HOME.encode() + b"/x")):
                entry = tarfile.TarInfo("app")
                entry.uname, entry.size = owner, len(data)
                archive.addfile(entry, io.BytesIO(data))
        self.assertEqual([p[1] for p in check.check_package(path)],
                         ["records the user name of its owner", "holds the path of someone's home folder"])

    def test_reads_debian_packages(self):
        def part(name, files):
            data = io.BytesIO()
            with tarfile.open(fileobj=data, mode="w:xz") as archive:
                for file, text in files.items():
                    entry = tarfile.TarInfo(file)
                    entry.uname, entry.size = "root", len(text)
                    archive.addfile(entry, io.BytesIO(text))
            data = data.getvalue()
            header = f"{name:<16}{0:<12}{0:<6}{0:<6}{100644:<8}{len(data):<10}`\n".encode()
            return header + data + b"\n" * (len(data) % 2)

        path = self.folder / "app.deb"
        control = part("control.tar.xz", {"control": b"Package: app"})
        path.write_bytes(b"!<arch>\n" + control + part("data.tar.xz", {"bin/a": LINUX_HOME.encode() + b"/x", "b": b"fine"}))
        self.assertEqual(list(check.check_package(path)),
                         [("app.deb/bin/a", "holds the path of someone's home folder")])
        path.write_bytes(b"!<arch>\n" + control)
        with self.assertRaises(SystemExit):
            list(check.check_package(path))

    @unittest.skipUnless(shutil.which("bsdtar") and shutil.which("zstd"), "needs libarchive-tools and zstd")
    def test_reads_packages_of_arch(self):
        (self.folder / "a").write_bytes(LINUX_HOME.encode() + b"/x")
        for owner, extra in (("root", []), ("jsmith", ["records the user name of an owner, 6 letters long"])):
            package = self.folder / f"{owner}.pkg.tar.zst"
            subprocess.run(["bsdtar", "--uname", owner, "--gname", "root", "--zstd", "-cf", str(package),
                            "-C", str(self.folder), "a"], check=True)
            self.assertEqual([problem for _, problem in check.check_package(package)],
                             [*extra, "holds the path of someone's home folder"])

    @unittest.skipUnless(shutil.which("mksquashfs"), "needs squashfs-tools")
    def test_reads_appimages(self):
        files = self.folder / "files"
        files.mkdir()
        (files / "a").write_bytes(LINUX_HOME.encode() + b"/x")
        subprocess.run(["mksquashfs", str(files), str(self.folder / "packed"), "-quiet", "-no-progress", "-comp", "zstd"],
                       check=True, stdout=subprocess.DEVNULL)
        # The start program: a header of 64 bytes, and a table of one entry with 64 bytes behind it
        header = bytearray(128)
        header[40:48], header[58:60], header[60:62] = (n.to_bytes(k, "little") for n, k in ((64, 8), (64, 2), (1, 2)))
        package = self.folder / "app.AppImage"
        package.write_bytes(header + (self.folder / "packed").read_bytes())
        self.assertEqual(list(check.check_package(package)),
                         [("app.AppImage/a", "holds the path of someone's home folder")])

    @unittest.skipUnless(shutil.which("7z"), "needs 7-Zip")
    def test_reads_installers(self):
        # 7-Zip goes by the content, so any archive will do.
        path = self.folder / "app-setup.exe"
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("SparkDesigner.exe", "fine")
            archive.writestr("lib/a.dll", LINUX_HOME + "/x.cpp" + " " * 99)
        self.assertEqual(list(check.check_package(path)),
                         [("app-setup.exe/lib/a.dll", "holds the path of someone's home folder")])

    @unittest.skipUnless(shutil.which("7z"), "needs 7-Zip")
    def test_knows_the_programs_of_installers(self):
        path = self.folder / "app-setup.exe"
        for program, is_known in (("SparkVault.exe", True), ("SparkBuild.exe", True), ("other.exe", False)):
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr(program, "fine")
            if is_known:
                self.assertEqual(list(check.check_package(path)), [])
            else:
                self.assertRaises(SystemExit, lambda: list(check.check_package(path)))

    def test_private_words_are_found_and_not_repeated(self):
        with mock.patch.dict(os.environ, SPARK3D_PRIVATE_WORDS="Ann\n\nSample Street\n"):
            found = self.problems("readme.txt", b"Made by ANN.")
            self.assertEqual(found, [("readme.txt", "holds a word from the private list")])
            self.assertEqual(self.problems("readme.txt", b"Annual planning"), [])

    def test_an_empty_folder_is_an_error(self):
        with self.assertRaises(SystemExit):
            list(check.check_package(self.folder))


class SourceTest(unittest.TestCase):
    def problems(self, files, email="1+ann@users.noreply.github.com"):
        with tempfile.TemporaryDirectory() as folder:
            for name, data in files.items():
                Path(folder, name).write_bytes(data)
            git = ["git", "-C", folder, "-c", "user.name=dev", "-c", f"user.email={email}", "-c", "commit.gpgsign=false"]
            subprocess.run([*git, "init", "-q"], check=True)
            subprocess.run([*git, "add", "."], check=True)
            subprocess.run([*git, "commit", "-q", "-m", "Add files"], check=True)
            return [problem for _, problem in check.check_source(folder)]

    def test_clean_source_passes(self):
        self.assertEqual(self.problems({"a.md": b"icon@2x.png, git@github.com, me@example.com, /home/user"}), [])

    def test_finds_details_in_files(self):
        self.assertEqual(self.problems({"a.md": f"See {WINDOWS_HOME}".encode()}),
                         ["holds the path of someone's home folder"])
        self.assertEqual(self.problems({"a.md": f"Ask {EMAIL}".encode()}), ["holds an e-mail address"])

    def test_finds_notes_in_pictures(self):
        note = b"\x89PNG\r\n\x1a\n" + (4).to_bytes(4, "big") + b"tEXt" + b"a\0bc" + b"\0\0\0\0"
        self.assertEqual(len(self.problems({"a.png": note, "b.jpg": b"\xff\xd8\xff\xe1\0\x10Exif\0\0"})), 2)

    def test_finds_addresses_in_commits(self):
        self.assertEqual(self.problems({"a.md": b"fine"}, email=EMAIL), ["holds an e-mail address"])


if __name__ == "__main__":
    unittest.main()
