"""Tests of scripts/setup_kicad_libraries.py."""

import importlib.util
import io
import json
import re
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEC = importlib.util.spec_from_file_location("setup_kicad_libraries", ROOT / "scripts/setup_kicad_libraries.py")
setup = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(setup)

OLD = "${KICAD8_3RD_PARTY}/3dmodels/maker/"
NEW = "${SPARK3D_KICAD_LIBRARIES}/maker/3dmodels/"


class SetupTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def test_keeps_only_what_kicad_needs_and_corrects_the_models(self):
        archive = self.folder / "a.zip"
        with zipfile.ZipFile(archive, "w") as files:
            files.writestr("footprints/A.pretty/a.kicad_mod", f'(model "{OLD}a.step")')
            files.writestr("symbols/A.kicad_sym", OLD)
            files.writestr("metadata.json", "{}")
            files.writestr("symbols/../../outside.txt", "x")
            files.writestr("symbols/.hidden", "x")
        out = self.folder / "out"
        setup.unpack(archive, out, {"version": "1", "paths": {OLD: NEW}})
        found = sorted(f.relative_to(out).as_posix() for f in out.rglob("*") if f.is_file())
        self.assertEqual(found, ["footprints/A.pretty/a.kicad_mod", "symbols/A.kicad_sym", "version.txt"])
        self.assertEqual((out / found[0]).read_text(), f'(model "{NEW}a.step")')
        self.assertEqual((out / found[1]).read_text(), OLD)
        self.assertTrue(setup.is_ready(out, {"version": "1"}))
        self.assertFalse(setup.is_ready(out, {"version": "2"}))

    def test_leaves_out_the_folder_around_everything(self):
        archive = self.folder / "a.tar.gz"
        with tarfile.open(archive, "w:gz") as files:
            entry = tarfile.TarInfo("library-1/symbols/A.kicad_sym")
            entry.size = 1
            files.addfile(entry, io.BytesIO(b"x"))
        setup.unpack(archive, self.folder / "out", {"version": "1", "topFolders": 1})
        self.assertTrue((self.folder / "out/symbols/A.kicad_sym").is_file())

    def test_every_library_is_installed_credited_and_known_to_the_app(self):
        manifest = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))
        names = [library["name"] for library in manifest["tools"]["kicad-libraries"]["libraries"]]
        source = (ROOT / "core/electronics/src/kicad_libraries.cpp").read_text(encoding="utf-8")
        makers = re.search(r"kMakers\[\] = \{(.*)\};", source).group(1)
        install = (ROOT / "cmake/InstallApp.cmake").read_text(encoding="utf-8")
        credits = (ROOT / "packaging/kicad/README.txt").read_text(encoding="utf-8")
        for library, name in zip(manifest["tools"]["kicad-libraries"]["libraries"], names):
            self.assertIn(f'"{name}"', makers)
            self.assertRegex(install, rf"foreach\(_maker [^)]*\b{name}\b")
            self.assertIn(library["homepage"], credits)
            self.assertIn(library["version"], credits)

    def test_the_names_of_kicads_libraries_belong_to_its_version(self):
        version = json.loads((ROOT / "tools-manifest.json").read_text(encoding="utf-8"))["tools"]["kicad"]["version"]
        source = (ROOT / "core/electronics/src/kicad_library_names.cpp").read_text(encoding="utf-8")
        self.assertIn(f"The libraries of KiCad {version},", source)


if __name__ == "__main__":
    unittest.main()
