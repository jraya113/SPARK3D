"""Tests scripts/make_installer.py."""

import hashlib
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "scripts" / "make_installer.py"
spec = importlib.util.spec_from_file_location("make_installer", SCRIPT)
make = importlib.util.module_from_spec(spec)
sys.path.insert(0, str(SCRIPT.parent))
spec.loader.exec_module(make)
import linux_packages as linux  # noqa: E402


class MakeInstallerTest(unittest.TestCase):
    def test_versions(self):
        self.assertEqual(make.version_of("v1.2.3-review.4"), "1.2.3-review.4")
        for tag in ("1.2.3", "v1.2", "v1.2.3 -x", "v1.2.3-$(x)"):
            with self.subTest(tag=tag), self.assertRaises(SystemExit):
                make.version_of(tag)
        self.assertEqual(make.version_of("v2027.1.1"), "2027.1.1")
        self.assertEqual(make.windows_file_version("2027.1.1"), "2027.1.1.0")
        self.assertEqual(make.windows_file_version("1.2.3-review.4"), "1.2.3.4")
        self.assertEqual(make.windows_file_version("1.2.3"), "1.2.3.0")
        self.assertEqual(make.windows_file_version("1.2.3-dev"), "1.2.3.0")
        self.assertEqual(linux.tilde_version("1.2.3-review.4"), "1.2.3~review.4")
        self.assertEqual(linux.tilde_version("1.2.3"), "1.2.3")
        self.assertEqual(linux.arch_version("1.2.3-review.4"), "1.2.3review.4")
        self.assertRegex(make.project_version(), r"^\d+\.\d+\.\d+$")

    def test_runtime(self):
        self.assertEqual(make.runtime_minor("14.50.35717"), "50")
        for version in (None, "", "15.1", "14"):
            with self.subTest(version=version), self.assertRaises(SystemExit):
                make.runtime_minor(version)

    def test_packages_without_a_version(self):
        self.assertEqual(linux.tidy_packages("libc6 (>= 2.38), libk5 (= ${binary:Version}), libk5, liba | libb (>= 1)"),
                         "libc6 (>= 2.38), libk5, liba | libb (>= 1)")

    def test_libraries_that_a_program_needs(self):
        headers = ("Dynamic Section:\n  NEEDED               libm.so.6\n  NEEDED               libz.so.1\n\n"
                   "Version References:\n  required from libm.so.6:\n"
                   "    0x06969189 0x00 03 GLIBC_2.29\n    0x09691a75 0x00 02 GLIBC_2.4\n")
        needs = linux.read_needs(headers)
        self.assertEqual(needs, {"libm.so.6": {"GLIBC_2.29", "GLIBC_2.4"}, "libz.so.1": set()})
        self.assertEqual(linux.newest({"GLIBC_2.4", "GLIBC_2.29", "GCC_3.0", "GLIBC_PRIVATE"}), ["GCC_3.0", "GLIBC_2.29"])

    def test_needs_of_rpm(self):
        libraries = {"ld-linux-x86-64.so.2": ["GLIBC_2.3"], "libX11.so.6": [], "libm.so.6": ["GLIBC_2.29"]}
        self.assertEqual(linux.rpm_needs(libraries), ["libX11.so.6()(64bit)", "libm.so.6(GLIBC_2.29)(64bit)"])
        text = linux.rpm_spec(make.APPS["spark-designer"], "1.2.3-review.4", ["libX11.so.6()(64bit)"], ["/opt/spark-designer"])
        for line in ("Obsoletes: spark3d", "Name: spark-designer", "Version: 1.2.3~review.4", "Requires: libX11.so.6()(64bit)", "AutoReqProv: no"):
            with self.subTest(line=line):
                self.assertIn(line, text.splitlines())

    def test_needs_of_arch(self):
        self.assertEqual(linux.arch_needs({"libGL.so.1": [], "libEGL.so.1": [], "libc.so.6": ["GLIBC_2.39"]}),
                         ["glibc", "libglvnd"])
        with self.assertRaisesRegex(SystemExit, "libnew.so.1"):
            linux.arch_needs({"libnew.so.1": []})

    @unittest.skipIf(os.name == "nt", "needs the links and rights of Linux")
    def test_layout(self):
        for app in make.APPS.values():
            with self.subTest(app=app.name), tempfile.TemporaryDirectory() as folder:
                program = Path(folder, "app", "bin", app.program)
                program.parent.mkdir(parents=True)
                program.touch(mode=0o700)
                root = Path(folder, "root")
                linux.lay_out(app, Path(folder, "app"), root)
                self.assertEqual((root / "opt" / app.package / "bin" / app.program).stat().st_mode & 0o777, 0o755)
                self.assertEqual((root / "usr/bin" / app.package).readlink(),
                                 Path("/opt", app.package, "bin", app.program))
                self.assertTrue((root / f"usr/share/applications/{app.package}.desktop").is_file())
                self.assertTrue((root / f"usr/share/icons/hicolor/scalable/apps/{app.package}.svg").is_file())

    @unittest.skipIf(os.name == "nt", "needs the links and rights of Linux")
    def test_old_places_still_lead_to_the_programs(self):
        app = make.APPS["spark-designer"]
        with tempfile.TemporaryDirectory() as folder:
            programs = Path(folder, "app", "bin")
            programs.mkdir(parents=True)
            for name in (app.program, "spark3d-pdm-server"):
                (programs / name).write_text(name)
            root = Path(folder, "root")
            linux.lay_out(app, Path(folder, "app"), root)
            self.assertEqual((root / "opt/spark3d/bin/spark3d-pdm-server").read_text(), "spark3d-pdm-server")
            self.assertEqual((root / "usr/bin/spark3d").readlink(), Path("spark-designer"))

    @unittest.skipIf(os.name == "nt", "needs a shell")
    def test_an_appimage_starts_the_program_by_its_own_place(self):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder, "bin", "SparkDesigner")
            program.parent.mkdir()
            program.write_text("#!/bin/sh\necho \"$0\" \"$1\"\n")
            program.chmod(0o755)
            run = Path(folder, "AppRun")
            run.write_text(linux.APP_RUN.format(program="SparkDesigner"))
            answer = subprocess.run(["sh", str(run), "a file.SPARK"], capture_output=True, text=True,
                                    env={**os.environ, "APPDIR": folder}).stdout
            self.assertEqual(answer, f"{program} a file.SPARK\n")

    def test_only_the_named_files_get_into_an_appimage(self):
        tool = json.loads((SCRIPT.parent.parent / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["appimage"]
        for library in tool["libraries"]:
            with self.subTest(library=library["url"]):
                self.assertRegex(library["url"], r"^https://.*_amd64\.deb$")
                self.assertRegex(library["sha256"], r"^[0-9a-f]{64}$")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "file")
            with self.assertRaisesRegex(SystemExit, "setup_tools"):
                linux.checked(path, "")
            path.write_bytes(b"abc")
            self.assertEqual(linux.checked(path, hashlib.sha256(b"abc").hexdigest()), b"abc")
            with self.assertRaisesRegex(SystemExit, "is not the file"):
                linux.checked(path, hashlib.sha256(b"abd").hexdigest())

    def test_the_appimage_of_kicad_brings_its_own_libraries(self):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder, "bin", "SparkDesigner")
            program.parent.mkdir()
            program.write_bytes(b"\x7fELF")
            self.assertEqual(linux.extra_packages(Path(folder)), [])
            kicad = Path(folder, "bin/toolchains/kicad/kicad.AppImage")
            kicad.parent.mkdir(parents=True)
            kicad.write_bytes(b"\x7fELF")
            self.assertEqual(linux.programs_in(Path(folder)), [program])
            self.assertEqual(linux.extra_packages(Path(folder)), ["fuse3"])

    def test_unknown_kind_of_package(self):
        with self.assertRaisesRegex(SystemExit, "AppImage"):
            linux.make_linux(make.APPS["spark-designer"], Path("app"), Path("Spark-Designer.snap"), "1.2.3")

    def test_uninstall_list_names_only_the_package(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(SystemExit):
                make.uninstall_list(folder)
            Path(folder, "qml", "deep").mkdir(parents=True)
            Path(folder, "app.exe").touch()
            Path(folder, "qml", "deep", "a $b.qml").touch()
            self.assertEqual(make.uninstall_list(folder).splitlines(), [
                'Delete "$INSTDIR\\app.exe"',
                'Delete "$INSTDIR\\qml\\deep\\a $$b.qml"',
                'RMDir "$INSTDIR\\qml\\deep"',
                'RMDir "$INSTDIR\\qml"',
            ])

    def test_the_program_knows_its_release(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(SystemExit):
                make.check_release(Path(folder), "v1.2.3")
            Path(folder, "SparkDesigner.exe").write_bytes(b"\0v1.2.3-review.2\0")
            make.check_release(Path(folder), "v1.2.3-review.2")
            with self.assertRaises(SystemExit):
                make.check_release(Path(folder), "v1.2.4")

    def test_every_app_has_its_files(self):
        for app in make.APPS.values():
            for name in (f"{app.icon}.ico", f"{app.icon}.svg", f"windows/{app.script}", f"windows/{app.side_picture}",
                         f"linux/{app.package}.desktop", f"linux/{app.mime}"):
                with self.subTest(app=app.name, name=name):
                    self.assertTrue((make.PACKAGING / name).exists())
            menu = (make.PACKAGING / "linux" / f"{app.package}.desktop").read_text(encoding="utf-8")
            self.assertIn(f"Exec=/usr/bin/{app.package}", menu)
            self.assertIn(f"Icon={app.package}\n", menu)


if __name__ == "__main__":
    unittest.main()
