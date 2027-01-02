#!/usr/bin/env python3
"""Checks the QML files of SPARK3D with Qt's own program qmllint.

    python3 scripts/check_qml.py                     looks for qmllint beside Qt and on the PATH
    python3 scripts/check_qml.py --qt FOLDER         takes the one of this Qt, for example
                                                     build/windows/vcpkg_installed/x64-windows

It finds misspelled properties, names that hide others, and broken syntax before a tablet shows them.
Nothing in the files is changed. Notes on what
only the running program knows are left out.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

FOLDERS = ("ui/phone/qml", "ui/tablet/qml", "ui/vault/qml", "ui/vault_app/qml")
# The files import each other by their places inside the program, which qmllint doesn't know.
INSIDE = re.compile(r'"qrc:/spark3d/ui/(\w+)/qml"')

# Objects that the program hands over, and what every item has, for the types in REGISTERED. Another name that qmllint
# can't find has to be an id in the same file.
HANDED_OVER = {"tabletBridge", "phone", "vault", "formArrows", "programName", "buildingsFirst", "parent", "width", "height"}
# Types that the program registers when it starts, which qmllint can't know
REGISTERED = re.compile(r"Spark3D\.(?:Viewport|Phone|Tablet)|^(?:SparkQuickVtkViewport|SparkPageView|SheetView) was|"
                        r"^Type anchors|^unknown grouped property scope anchors")
# A page that is only known while the program runs
PAGE = re.compile(r'^Member "\w+" not found on type "QObject"')
ID = re.compile(r"\bid:\s*(\w+)")


def find_qmllint(qt):
    """The path of qmllint, or None."""
    name = "qmllint.exe" if os.name == "nt" else "qmllint"
    if qt:
        for folder in ("bin", "tools/Qt6/bin", "lib/qt6/bin", "libexec"):
            if (Path(qt) / folder / name).is_file():
                return str(Path(qt) / folder / name)
        return None
    return shutil.which("qmllint6") or shutil.which("qmllint")


def qml_imports(qmllint, qt):
    """The folders with Qt's own modules beside this qmllint."""
    start = Path(qt) if qt else Path(qmllint).resolve().parent
    places = [start, *start.parents[:3]]
    found = [place / sub for place in places for sub in ("qml", "Qt6/qml", "lib/qt6/qml")]
    return [str(place) for place in found if (place / "QtQuick").is_dir()][:1]


def copy_for_check(root, target):
    """Copies the QML files with imports that work from a folder, and gives back the copies."""
    copies = []
    for folder in FOLDERS:
        for source in sorted((root / folder).glob("*")):
            copy = target / folder / source.name
            copy.parent.mkdir(parents=True, exist_ok=True)
            text = source.read_text(encoding="utf-8")
            # qmllint counts the characters of each line end, so a copy has the same ones on Windows.
            copy.write_text(INSIDE.sub(r'"../../\1/qml"', text), encoding="utf-8", newline="\n")
            if source.suffix == ".qml":
                copies.append(copy)
    return copies


def is_known(note, text):
    """Whether the program or the same file gives a meaning to what qmllint can't find."""
    message = note.get("message", "")
    if REGISTERED.search(message) or PAGE.search(message):
        return True
    if note.get("id") == "unqualified":
        start = note.get("charOffset", 0)
        name = text[start:start + note.get("length", 0)]
        return name in HANDED_OVER or name in ID.findall(text)
    return False


def notes_of(report):
    """Path, line and text of each note that counts, from the JSON of qmllint."""
    for file in report.get("files", []):
        text = Path(file["filename"]).read_text(encoding="utf-8")
        for note in file.get("warnings", []):
            if note.get("type") != "info" and not is_known(note, text):
                yield file["filename"], note.get("line", 0), note.get("message", "")


def check(root, qmllint, qt):
    """The notes on the files below `root`, as lines of text."""
    with tempfile.TemporaryDirectory() as folder:
        target = Path(folder).resolve()
        command = [qmllint, "--json", "-"]
        for place in qml_imports(qmllint, qt):
            command += ["-I", place]
        command += map(str, copy_for_check(root, target))
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", check=False)
        try:
            report = json.loads(done.stdout)
        except json.JSONDecodeError:
            raise SystemExit(f"qmllint did not answer: {done.stderr.strip() or done.stdout.strip()}") from None
        return [f"{Path(path).resolve().relative_to(target).as_posix()}:{line}: {text}" for path, line, text in notes_of(report)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("root", nargs="?", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--qt", help="the folder of Qt")
    options = parser.parse_args()
    qmllint = find_qmllint(options.qt)
    if not qmllint:
        print("qmllint was not found. Name the folder of Qt with --qt.")
        return 2
    notes = check(options.root, qmllint, options.qt)
    print("\n".join(notes) if notes else "The QML files are in order")
    return 1 if notes else 0


if __name__ == "__main__":
    sys.exit(main())
