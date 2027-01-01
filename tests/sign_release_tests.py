"""Tests scripts/sign_release.py. Needs openssl 3."""

import base64
import hashlib
import importlib.util
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent.parent / "scripts" / "sign_release.py"
spec = importlib.util.spec_from_file_location("sign_release", SCRIPT)
sign = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sign)

PASSWORD = "only for tests"


class SignReleaseTest(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.addCleanup(self.work.cleanup)
        self.key = Path(self.work.name, "key")
        self.public = Path(self.work.name, "public")
        self.folder = Path(self.work.name, "release")
        self.folder.mkdir()
        sign.make_key(self.key, PASSWORD, self.public)

    def test_the_key_is_locked_and_never_replaced(self):
        self.assertIn("ENCRYPTED", self.key.read_text())
        with self.assertRaises(SystemExit):
            sign.public_key(self.key, "wrong password")
        with self.assertRaises(SystemExit):
            sign.make_key(self.key, PASSWORD, self.public)
        with self.assertRaises(SystemExit):
            sign.make_key(sign.ROOT / "key", PASSWORD, self.public)

    def test_the_folder_gets_sums_and_a_signature(self):
        package = self.folder / "Spark-Designer-v1.2.3-linux-x64.deb"
        package.write_bytes(b"content")
        self.assertEqual(sign.sign_folder(self.folder, "v1.2.3", self.key, PASSWORD), [package.name])
        self.assertEqual((self.folder / sign.SUMS).read_text(), f"{hashlib.sha256(b'content').hexdigest()}  {package.name}\n")
        lines = (self.folder / sign.SIGNATURE).read_text().splitlines()
        self.assertEqual(lines[2], "trusted comment: Spark Designer v1.2.3")
        signature = base64.b64decode(lines[1])
        self.assertEqual((signature[:2], len(signature)), (b"ED", 74))
        public = base64.b64decode(self.public.read_text().splitlines()[1])
        self.assertEqual((public[:2], len(public)), (b"Ed", 42))
        self.assertEqual(signature[2:10], public[2:10])
        # Again, without counting its own files
        self.assertEqual(sign.sign_folder(self.folder, "v1.2.3", self.key, PASSWORD), [package.name])

    def test_files_of_another_version_are_refused(self):
        with self.assertRaises(SystemExit):
            sign.sign_folder(self.folder, "v1.2.3", self.key, PASSWORD)
        (self.folder / "Spark-Designer-v1.2.2-linux-x64.deb").touch()
        for tag in ("v1.2.3", "1.2.2"):
            with self.subTest(tag=tag), self.assertRaises(SystemExit):
                sign.sign_folder(self.folder, tag, self.key, PASSWORD)


if __name__ == "__main__":
    unittest.main()
