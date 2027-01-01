"""Tests scripts/release_files.py."""

import importlib.util
import subprocess
import sys
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "scripts" / "release_files.py"
spec = importlib.util.spec_from_file_location("release_files", SCRIPT)
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)


def run(*arguments):
    return subprocess.run([sys.executable, str(SCRIPT), *arguments], capture_output=True, text=True, encoding="utf-8")


class ReleaseFilesTest(unittest.TestCase):
    def setUp(self):
        self.labels = release.labels(release.NOTES.read_text(encoding="utf-8"), "v1.2.3")

    def test_every_file_of_a_release_has_a_label(self):
        for program, ends in {
            "Spark-Designer": ("windows-x64-setup.exe", "windows-x64.zip", "linux-x64.deb", "linux-x64.rpm",
                        "linux-x64.pkg.tar.zst", "linux-x64.AppImage", "linux-x64.tar.gz", "android-arm64.apk",
                        "calculix-source.tar", "kicad-source.tar"),
            "Spark-Vault": ("windows-x64-setup.exe", "linux-x64.deb", "linux-x64.rpm", "linux-x64.pkg.tar.zst",
                            "linux-x64.AppImage", "android-arm64.apk"),
        }.items():
            for end in ends:
                with self.subTest(program=program, end=end):
                    self.assertIn(f"{program}-v1.2.3-{end}", self.labels)
        self.assertEqual(len(self.labels), 16)

    def test_labels_name_the_processor_of_the_file(self):
        for name, label in self.labels.items():
            with self.subTest(name=name):
                self.assertEqual("-x64" in name, "Intel or AMD, 64-bit (x64)" in label)
                self.assertEqual("-arm64" in name, "ARM, 64-bit (arm64)" in label)
                self.assertNotIn("#", label)  # GitHub's program splits the line there.
                self.assertNotIn("{", name)

    def test_program(self):
        result = run("v1.2.3", "some folder/Spark-Designer-v1.2.3-windows-x64-setup.exe")
        self.assertEqual(result.returncode, 0, result.stderr)
        path, label = result.stdout.rstrip("\n").split("#")
        self.assertEqual(Path(path), Path("some folder/Spark-Designer-v1.2.3-windows-x64-setup.exe"))
        self.assertEqual(label, "Spark Designer for Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Setup (.exe)")

    def test_unknown_file(self):
        result = run("v1.2.3", "Spark-Designer-v1.2.3-windows-arm64-setup.exe")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Spark-Designer-v1.2.3-windows-arm64-setup.exe", result.stderr)
        self.assertEqual(result.stdout, "")


if __name__ == "__main__":
    unittest.main()
