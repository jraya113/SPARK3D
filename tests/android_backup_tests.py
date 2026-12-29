"""Checks that Android keeps the files of the app, such as copies from a vault, on the device."""

import unittest
import xml.etree.ElementTree as ElementTree
from pathlib import Path

ANDROID = Path(__file__).resolve().parent.parent / "android"
NAME = "{http://schemas.android.com/apk/res/android}"


class AndroidBackupTest(unittest.TestCase):
    def test_backup_is_off(self):
        app = ElementTree.parse(ANDROID / "AndroidManifest.xml").getroot().find("application")
        self.assertEqual(app.get(NAME + "allowBackup"), "false")
        self.assertEqual(app.get(NAME + "dataExtractionRules"), "@xml/data_extraction_rules")

    def test_nothing_moves_to_another_device(self):
        rules = ElementTree.parse(ANDROID / "res" / "xml" / "data_extraction_rules.xml").getroot()
        for kind in ("cloud-backup", "device-transfer"):
            part = rules.find(kind)
            self.assertIsNotNone(part, kind)
            self.assertEqual(part.findall("include"), [], kind)
            left_out = {each.get("domain") for each in part.findall("exclude")}
            self.assertEqual(left_out, {"root", "file", "database", "sharedpref", "external"}, kind)


if __name__ == "__main__":
    unittest.main()
