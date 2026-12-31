"""Tests scripts/make_installer.py."""

import importlib.util
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "scripts" / "make_installer.py"
spec = importlib.util.spec_from_file_location("make_installer", SCRIPT)
make = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make)


class MakeInstallerTest(unittest.TestCase):
    def test_versions(self):
        self.assertEqual(make.version_of("v1.2.3-review.4"), "1.2.3-review.4")
        for tag in ("1.2.3", "v1.2", "v1.2.3 -x", "v1.2.3-$(x)"):
            with self.subTest(tag=tag), self.assertRaises(SystemExit):
                make.version_of(tag)
        self.assertEqual(make.windows_file_version("1.2.3-review.4"), "1.2.3.4")
        self.assertEqual(make.windows_file_version("1.2.3"), "1.2.3.0")
        self.assertEqual(make.windows_file_version("1.2.3-dev"), "1.2.3.0")
        self.assertEqual(make.debian_version("1.2.3-review.4"), "1.2.3~review.4")
        self.assertRegex(make.project_version(), r"^\d+\.\d+\.\d+$")

    def test_runtime(self):
        self.assertEqual(make.runtime_minor("14.50.35717"), "50")
        for version in (None, "", "15.1", "14"):
            with self.subTest(version=version), self.assertRaises(SystemExit):
                make.runtime_minor(version)

    def test_packages_without_a_version(self):
        self.assertEqual(make.tidy_packages("libc6 (>= 2.38), libk5 (= ${binary:Version}), libk5, liba | libb (>= 1)"),
                         "libc6 (>= 2.38), libk5, liba | libb (>= 1)")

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
            Path(folder, "SPARK3D.exe").write_bytes(b"\0v1.2.3-review.2\0")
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
