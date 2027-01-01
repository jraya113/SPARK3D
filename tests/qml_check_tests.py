"""Tests scripts/check_qml.py, and that the QML files of this repository are in order. Set SPARK3D_QT to the folder of Qt."""

import importlib.util
import os
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("check_qml", ROOT / "scripts" / "check_qml.py")
qml = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qml)

QT = os.environ.get("SPARK3D_QT")
QMLLINT = qml.find_qmllint(QT)


@unittest.skipUnless(QMLLINT, "qmllint was not found")
class QmlTest(unittest.TestCase):
    def notes(self, text):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / "ui" / "tablet" / "qml" / "Trial.qml"
            file.parent.mkdir(parents=True)
            file.write_text("import QtQuick\n" + text, encoding="utf-8")
            return qml.check(Path(folder), QMLLINT, QT)

    def test_finds_mistakes(self):
        for text in ("Item { widht: 5 }", "Item { width: withd }", "Item { width: }", "Rectangle { Itm {} }",
                     "Item { id: here; width: here.hight }"):
            with self.subTest(text):
                self.assertTrue(self.notes(text))

    def test_allows_what_the_program_hands_over(self):
        self.assertEqual(self.notes("Item { visible: tabletBridge.hasHost }"), [])

    def test_this_repository(self):
        self.assertEqual(qml.check(ROOT, QMLLINT, QT), [])


if __name__ == "__main__":
    unittest.main()
