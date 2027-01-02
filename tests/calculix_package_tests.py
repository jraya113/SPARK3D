"""Tests the scripts that build, check and pack CalculiX, and what the package takes from it."""

import importlib.util
import json
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


check = load("check_solver")
source = load("make_calculix_source")
build = load("build_calculix")
TOOLS = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]
MANIFEST = TOOLS["calculix"]


class CalculixPackageTest(unittest.TestCase):
    def test_reads_the_results_of_both_systems(self):
        # On Windows, exponents have three digits and the columns can touch.
        text = (" displacements (vx,vy,vz) for set ALL and time  0.1000000E+01\n\n"
                "         1 -1.000000E-02  2.000000E-03 -9.500000E-01\n"
                "         2-1.000000E-002-2.000000E-003-8.500000E-001\n")
        self.assertEqual(check.read_rows(text, 3), [[-0.01, 0.002, -0.95], [-0.01, -0.002, -0.85]])
        self.assertEqual(check.read_rows(text, 1), [], "the time in the heading is no result")

    def test_reads_vibrations_and_buckling_forces(self):
        modes = "".join(f"      {n}   0.68E+07   0.26E+04   0.{n}000000E+03   0.0000000E+00\n" for n in range(1, 7))
        self.assertEqual(check.read_results("vibration", modes), ([100.0, 200.0, 300.0, 400.0, 500.0, 600.0], 100.0))
        forces = "".join(f"      {n}   0.{n}000000E+06\n" for n in range(1, 7))
        self.assertEqual(check.read_results("buckling", forces)[1], 1e5)
        self.assertIsNone(check.read_results("buckling", "")[1], "a study without results is noticed")

    def test_sees_wrong_results(self):
        self.assertLess(check.different([-1.0, -0.5], [-1.0, -0.500001]), 1e-5)
        self.assertAlmostEqual(check.different([-1.0, -0.4], [-1.0, -0.5]), 0.1)

    def test_sees_a_wrong_node_in_a_large_study(self):
        rows = []
        for bar in range(3):
            pull = check.stretch(bar)
            rows += [[pull * i / 10, -0.03 * pull * j, -0.03 * pull * k] for i in range(11) for j in (0, 1) for k in (0, 1)]
        text = "\n".join(f"{n + 1} " + " ".join(f"{value:.6E}" for value in row) for n, row in enumerate(rows))
        self.assertLess(check.large_error(text, 3), 1e-5)
        self.assertGreater(check.large_error(text.replace("3.000000E-03", "3.100000E-03"), 3), 1e-2)
        self.assertIsNone(check.large_error(text[:text.rindex("\n")], 3))

    def test_a_package_without_calculix_is_noticed(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertIsNone(check.find_solver(Path(folder)))
        for place in ("toolchains/calculix/ccx.exe", "bin/toolchains/calculix/ccx"):
            with self.subTest(place=place), tempfile.TemporaryDirectory() as folder:
                program = Path(folder, place)
                program.parent.mkdir(parents=True)
                program.touch()
                self.assertEqual(check.find_solver(Path(folder)), program)

    def test_the_package_gets_calculix(self):
        rules = (ROOT / "cmake" / "InstallApp.cmake").read_text(encoding="utf-8")
        for system, ending in (("windows", "win-x64"), ("linux", "linux-x64")):
            with self.subTest(system=system):
                platform = MANIFEST["platforms"][f"{system}-x64"]
                folder, found = f'toolchains/{platform["expectedSubdir"]}/{Path(platform["archiveName"]).stem}', f"-{ending}"
                self.assertEqual(platform["archiveName"], MANIFEST[f"{system}Build"]["archiveName"])
                self.assertTrue(folder.endswith(found))
                self.assertIn(folder.removesuffix(ending), rules, "InstallApp.cmake has another version than tools-manifest.json")
                self.assertIn(f'"{ending}"', rules)
        self.assertIn('/toolchains/calculix"', rules)

    def test_every_source_file_has_an_address_and_a_checksum(self):
        files = list(source.sources(TOOLS))
        names = [name for name, _, _ in files]
        self.assertIn(f'ccx_{MANIFEST["version"].removesuffix(".0")}.src.tar.bz2', names)
        self.assertIn("appimage/fuse-3.15.0.tar.xz", names)
        for name in source.RECIPE:
            self.assertTrue((ROOT / name).is_file(), name)
        self.assertEqual(len(names), len(set(names)))
        for name, url, checksum in files:
            with self.subTest(name=name):
                self.assertTrue(url.startswith("https://"))
                self.assertRegex(checksum, r"^[0-9a-f]{64}$")

    def test_every_download_is_checked_with_sha256(self):
        def checksums(value):
            if isinstance(value, list):
                value = dict(enumerate(value))
            if isinstance(value, dict):
                if "algorithm" in value:
                    yield value
                for each in value.values():
                    yield from checksums(each)

        found = list(checksums(json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))))
        self.assertGreater(len(found), 5)
        for checksum in found:
            self.assertEqual(checksum["algorithm"], "sha256")
            self.assertRegex(checksum["value"], r"^[0-9a-f]{64}$")

    def test_the_source_archive_names_no_user(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder, "Spark-Designer-calculix-source.tar")
            source.pack(output, [("README.txt", b"text"), ("src/build.sh", b"make")])
            with tarfile.open(output) as archive:
                entries = archive.getmembers()
            self.assertEqual([e.name for e in entries],
                             ["Spark-Designer-calculix-source/README.txt", "Spark-Designer-calculix-source/src/build.sh"])
            self.assertEqual({(e.uname, e.gname, e.uid, e.mtime) for e in entries}, {("", "", 0, 0)})

    def test_the_source_archive_is_the_same_on_windows(self):
        with tempfile.TemporaryDirectory() as folder:
            for name in source.RECIPE:
                copy = Path(folder, name)
                copy.parent.mkdir(parents=True, exist_ok=True)
                copy.write_bytes((ROOT / name).read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
            files = source.recipe(Path(folder))
        self.assertEqual([name for name, _ in files], list(source.RECIPE))
        self.assertFalse(any(b"\r" in data for _, data in files))
        self.assertEqual(files, source.recipe())

    def test_cephes_in_the_program_is_noticed(self):
        line = "/usr/lib/gcc/x86_64-w64-mingw32/13-posix/../../../../x86_64-w64-mingw32/lib/../lib/libmingwex.a(lib64_libmingwex_a-{}.o)\n"
        clean = line.format("pow") + line.format("hypot") + "/usr/lib/gcc/13-posix/libgfortran.a(write.o)\n"
        self.assertEqual(set(build.runtime_parts(clean)), {"libmingwex", "libgfortran"})
        self.assertEqual(build.cephes_parts(clean), [])
        self.assertEqual(build.cephes_parts(clean + line.format("sinhl") + line.format("tgamma")), ["sinhl", "tgamma"])

    def test_the_build_names_every_source(self):
        recipe = MANIFEST["windowsBuild"]
        self.assertEqual({s["part"] for s in recipe["sources"] if "part" in s}, {"CALCULIX", "ARPACK", "LAPACK", "SPOOLES"})
        for listed in recipe["sources"]:
            with self.subTest(name=listed["name"]):
                self.assertTrue(listed["url"].startswith("https://"))
                self.assertRegex(listed["sha256"], r"^[0-9a-f]{64}$")
        self.assertNotIn("arpack96", json.dumps(recipe))
        for system in build.SYSTEMS.values():
            with self.subTest(system=system.build):
                self.assertEqual(set(MANIFEST[system.build]["compiler"]), set(system.packages))
                notices = (build.RECIPE / system.notices).read_text(encoding="utf-8")
                for name in system.licenses:
                    self.assertIn(f"`{name}`", notices)

    def test_libraries_that_a_computer_may_not_have_are_noticed(self):
        linux = build.needed_libraries(build.SYSTEMS["linux"], "  NEEDED               libm.so.6\n  NEEDED               libgomp.so.1\n")
        self.assertEqual(linux - build.SYSTEMS["linux"].libraries, {"libgomp.so.1"})
        windows = build.needed_libraries(build.SYSTEMS["windows"], "\tDLL Name: KERNEL32.dll\n\tDLL Name: libgfortran-5.dll\n")
        self.assertEqual(windows - build.SYSTEMS["windows"].libraries, {"libgfortran-5.dll"})

    def test_the_same_build_gives_the_same_archive(self):
        files = {"top/doc/a.txt": b"text", "top/bin/ccx.exe": b"program"}
        with tempfile.TemporaryDirectory() as folder:
            first, second = Path(folder, "1.zip"), Path(folder, "2.zip")
            build.pack(first, files)
            build.pack(second, dict(reversed(files.items())))
            self.assertEqual(first.read_bytes(), second.read_bytes())
            with zipfile.ZipFile(first) as archive:
                self.assertEqual(archive.read("top/bin/ccx.exe"), b"program")


if __name__ == "__main__":
    unittest.main()
