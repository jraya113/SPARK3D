"""Tests scripts/check_solver.py and scripts/make_calculix_source.py, and what the package takes from CalculiX."""

import importlib.util
import json
import tarfile
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


check = load("check_solver")
source = load("make_calculix_source")
MANIFEST = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["calculix"]


class CalculixPackageTest(unittest.TestCase):
    def test_reads_the_results_of_both_systems(self):
        # On Windows, exponents have three digits and the columns can touch.
        text = (" displacements (vx,vy,vz) for set ALL and time  0.1000000E+01\n\n"
                "         1 -1.000000E-02  2.000000E-03 -9.500000E-01\n"
                "         2-1.000000E-002-2.000000E-003-8.500000E-001\n")
        self.assertEqual(check.read_movements(text), [-0.95, -0.85])

    def test_sees_wrong_results(self):
        self.assertLess(check.different([-1.0, -0.5], [-1.0, -0.500001]), 1e-5)
        self.assertAlmostEqual(check.different([-1.0, -0.4], [-1.0, -0.5]), 0.1)

    def test_a_package_without_calculix_is_noticed(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertIsNone(check.find_solver(Path(folder)))
            program = Path(folder, "toolchains", "calculix", "ccx.exe")
            program.parent.mkdir(parents=True)
            program.touch()
            self.assertEqual(check.find_solver(Path(folder)), program)

    def test_the_package_gets_calculix(self):
        rules = (ROOT / "cmake" / "InstallApp.cmake").read_text(encoding="utf-8")
        windows = MANIFEST["platforms"]["windows-x64"]
        folder = f'toolchains/{windows["expectedSubdir"]}/{Path(windows["archiveName"]).stem}'
        self.assertIn(folder, rules, "the version in InstallApp.cmake is not the one in tools-manifest.json")
        self.assertIn('DESTINATION "toolchains/calculix"', rules)
        self.assertIn("calculix-ccx", (ROOT / "scripts" / "make_installer.py").read_text(encoding="utf-8"))

    def test_every_source_file_has_an_address_and_a_checksum(self):
        files = list(source.sources(MANIFEST["platforms"]["windows-x64"]))
        names = [name for name, _, _ in files]
        self.assertIn(f'src/downloads/ccx_{MANIFEST["version"].removesuffix(".0")}.src.tar.bz2', names)
        self.assertEqual(len(names), len(set(names)))
        for name, url, checksum in files:
            with self.subTest(name=name):
                self.assertTrue(url.startswith("https://"))
                self.assertRegex(checksum, r"^[0-9a-f]{64}$")

    def test_the_source_archive_names_no_user(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder, "SPARK3D-calculix-source.tar")
            source.pack(output, [("README.txt", b"text"), ("src/build.sh", b"make")])
            with tarfile.open(output) as archive:
                entries = archive.getmembers()
            self.assertEqual([e.name for e in entries],
                             ["SPARK3D-calculix-source/README.txt", "SPARK3D-calculix-source/src/build.sh"])
            self.assertEqual({(e.uname, e.gname, e.uid, e.mtime) for e in entries}, {("", "", 0, 0)})


if __name__ == "__main__":
    unittest.main()
