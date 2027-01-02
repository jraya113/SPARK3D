#!/usr/bin/env python3
"""Finds texts that still call the program by its old name, SPARK3D. It is called Spark Designer.

    python3 scripts/product_name.py            lists them, and fails when there are any
    python3 scripts/product_name.py --write    corrects them

Run it after joining a branch that began before the new name. It looks at the texts of the program, its tests and its
documents. Comments in the code and internal names (spark3d::, SPARK3D_..., CMake targets) keep the old name.

Names that files, vaults, settings or other programs rely on must never change. KEPT, KEPT_TEXTS and KEPT_IN list them.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OLD, NEW = "SPARK3D", "Spark Designer"

CODE = {".cpp", ".hpp", ".h", ".qml", ".js", ".java", ".mm"}
DOCUMENTS = {".md", ".html"}
SKIPPED = (
    "CHANGELOG.md",  # What was written about older versions
    "CLAUDE.md",
    "docs/",  # Plans from before
    "external/",
    "ios/",  # Work on it is stopped.
    "scripts/",  # Their texts are for programmers, and they use old names on purpose.
)

# The old name inside of these stays everywhere.
KEPT = re.compile(
    r"SPARK3D_[A-Z0-9]"            # Macros, and variables of the environment
    r"|(?<=called )SPARK3D|(?<=installed )SPARK3D|(?<=pinned )SPARK3D|SPARK3D is now called"  # Texts about the change
    r"|jraya113/SPARK3D"           # The address on GitHub
    r"|license:SPARK3D"            # A link inside the About window
    r"|SPARK3D-print-"             # Folders for a moment
    r"|SPARK3D-\*"                 # Downloads of older versions, which are still found
    r"|SPARK3D-BIM"                # The add-on that the Building tab came from
    r"|\(name \\\"SPARK3D\\\""     # The line in KiCad's lists that the new one replaces, in a test
    r"|Hello SPARK3D"              # What a program in the tests writes on its display
    r"|\"SPARK3D (?:document|presentation|drawing)\""  # The format of a file, in JSON
    r"|SPARK3D\.(?:Document|Assembly|Drawing|Presentation)\b"  # File types in the registry of Windows
)

# Whole texts that are written into files, vaults or the password store, and read again.
KEPT_TEXTS = {
    "SPARK3D document", "SPARK3D presentation", "SPARK3D drawing",  # The format of a file
    "SPARK3D circuit", "SPARK3D circuit 120 V",  # Circuits in an IFC file
    "SPARK3D PDM", "SPARK3D PDM server",  # How a server of a vault tells what it is
    "SPARK3D Google Drive", "SPARK3D Google Drive/client", "SPARK3D AI Chat",  # Entries in the password store
    "SPARK3D Copies", "SPARK3D Vault",  # Folders in Documents that older versions made
}

# Files where the name alone, "SPARK3D", is not for people.
KEPT_IN = {
    "core/bim/src/ifc_file.hpp": "marks sizes in IFC files, and the program that wrote one",
    "core/electronics/src/kicad_libraries.cpp": "the line in KiCad's lists that the new one replaces",
    "core/package/src/manifest.cpp": "the program that wrote a file, which FILE_FORMAT.md names",
    "services/mcp/src/bridge.cpp": "the folder with the address for AI programs",
    "services/pdm/src/google_account.cpp": "settings",
    "services/pdm/src/vault_server.cpp": "the author of changes that the server makes itself",
    "ui/desktop/src/settings.hpp": "settings",
    "ui/help/src/about_window.cpp": "the key of the license text",
    "ui/help/src/manual_window.cpp": "settings",
    "ui/shell/src/main.cpp": "folders for recovery copies, pictures and updates",
    "ui/vault/src/vault_viewer.cpp": "settings",
    "ui/desktop/src/spark_programs.cpp": "the program file of older versions",
    "tests/help_tests.cpp": "the key of the license text",
    "tests/bim/bim_ifc_exchange_tests.cpp": "the program that wrote an IFC file",
}
SETTINGS = re.compile(r"QSettings")  # In tests, a line with the place of the settings

TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/"""                          # Comments
    r"""|R"(?P<mark>[^(\s]*)\(.*?\)(?P=mark)\""""      # Raw texts of C++
    r"""|"(?:\\.|[^"\\\n])*\"""", re.S)
TOKEN_JS = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|`(?:\\.|[^`\\])*`""", re.S)


def new_text(text):
    """The text with the new name. Names of files and folders have their own form of it."""
    kept = [(m.start(), m.end()) for m in KEPT.finditer(text)]

    def replace(match):
        if any(start <= match.start() < end for start, end in kept):
            return match.group()
        rest = text[match.end():]
        if rest.startswith(".exe") or text[:match.start()].endswith(("bin/", "package/")):
            return "SparkDesigner"
        if re.match(r"-(?:v\d|\{TAG\}|<version>|\" \+)|-\"", rest):
            return "Spark-Designer"
        if rest.startswith(".mcpb"):
            return "Spark-Designer"
        return NEW

    return re.sub(OLD + r"(?![A-Z])", replace, text)  # Not in an ending such as .SPARK3DDRAW


def new_code(text, name):
    suffix = Path(name).suffix

    def replace(match):
        token = match.group()
        if token.startswith(("//", "/*")) or OLD not in token:
            return token
        inside = token.strip("\"'`")
        if inside in KEPT_TEXTS or (inside == OLD and name in KEPT_IN):
            return token
        start = text.rfind("\n", 0, match.start()) + 1
        if inside == OLD and SETTINGS.search(text[start:match.start()]):
            return token
        return new_text(token)

    return (TOKEN_JS if suffix in {".js", ".qml"} else TOKEN).sub(replace, text)


def corrected(name, text):
    suffix = Path(name).suffix
    return new_code(text, name) if suffix in CODE else new_text(text)


def files():
    listed = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, check=True, capture_output=True, text=True).stdout
    return [name for name in listed.split("\0") if Path(name).suffix in CODE | DOCUMENTS and not name.startswith(SKIPPED)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--write", action="store_true", help="correct the files")
    options = parser.parse_args()
    found = 0
    for name in files():
        path = ROOT / name
        before = path.read_bytes().decode("utf-8")  # Leaves the ends of the lines as they are.
        after = corrected(name, before)
        if after == before:
            continue
        for number, (old, new) in enumerate(zip(before.split("\n"), after.split("\n")), 1):
            if old != new:
                found += 1
                if not options.write:
                    print(f"{name}:{number}: {old.strip()[:160]}")
        if options.write:
            path.write_bytes(after.encode("utf-8"))
    if options.write:
        print(f"{found} lines corrected")
    elif found:
        sys.exit(f"[ERROR] {found} lines still say {OLD}. Correct them with: python3 scripts/product_name.py --write")
    else:
        print(f"[OK] no text calls the program {OLD}")


if __name__ == "__main__":
    main()
