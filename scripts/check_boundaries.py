#!/usr/bin/env python3
"""Fails when a part of SPARK3D uses a library or a layer that CLAUDE.md, section 4, forbids there.

    python3 scripts/check_boundaries.py            checks this repository
    python3 scripts/check_boundaries.py FOLDER     checks another copy of it

It reads the #include lines of the C++ files and the libraries that CMake files name. It does not
follow a header into the headers that it includes itself.
"""

import re
import sys
from pathlib import Path

SOURCES = {".h", ".hh", ".hpp", ".hxx", ".c", ".cc", ".cpp", ".cxx", ".mm", ".inl", ".ipp"}
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

# For each library or layer: the headers that belong to it, and its names in CMake files.
QT = ("Qt",
      # Quantity_Color.hxx is Open CASCADE: after the Q of a Qt class comes a capital letter.
      re.compile(r"(?:^|/)Q[A-Z]\w*(?:\.h)?$|^Qt\w*/|^q[a-z]+\.h$"),
      re.compile(r"\bQt[56]?::|\bfind_package\s*\(\s*Qt", re.I))
OCCT = ("Open CASCADE",
        re.compile(r"\.hxx$|^opencascade/"),  # No other library here ends its headers in .hxx.
        re.compile(r"\bTK[A-Z]\w*|\bTKernel\b|\bfind_package\s*\(\s*OpenCASCADE|\bOpenCASCADE_\w+"))
VTK = ("VTK",
       re.compile(r"(?:^|/)vtk\w*\.h$"),
       re.compile(r"\bVTK::|\bfind_package\s*\(\s*VTK"))
UI = ("/ui",
      re.compile(r"(?:^|/)ui/"),
      re.compile(r"\bspark3d(?:::|_)ui_"))
DESKTOP = ("/ui/desktop",
           re.compile(r"(?:^|/)ui/desktop/|(?:^|/)\.\./desktop/"),
           re.compile(r"\bspark3d(?:::|_)ui_(?:desktop|widgets|vault_windows)\b"))

RULES = {
    "core": (QT, UI),
    "core/bim": (OCCT,),
    "core/process": (OCCT,),
    "core/package": (OCCT,),
    "core/machining": (OCCT,),
    "core/meshedit": (OCCT,),
    "core/scan": (OCCT,),
    "viewport": (UI,),
    "viewport/render": (QT, VTK),
    "ui": (OCCT,),
    "ui/tablet": (DESKTOP,),
    "ui/phone": (DESKTOP,),
    "services/mcp": (QT,),
    "services/automation": (QT,),
    "services/voice": (QT,),
    "services/plugins": (QT,),
}


def check(root):
    """Yields a line for each place that breaks a rule."""
    for folder, forbidden in RULES.items():
        if not (root / folder).is_dir():
            # A folder that was renamed must not make its rule pass unseen.
            yield f"{folder}: this folder is missing. Correct RULES in scripts/check_boundaries.py"
            continue
        for path in sorted((root / folder).rglob("*")):
            is_cmake = path.name == "CMakeLists.txt" or path.suffix == ".cmake"
            if not path.is_file() or not (is_cmake or path.suffix in SOURCES):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for number, line in enumerate(text.splitlines(), 1):
                for name, header, library in forbidden:
                    if is_cmake:
                        broken = library.search(line.split("#", 1)[0])
                    else:
                        include = INCLUDE.match(line)
                        broken = include and header.search(include.group(1))
                    if broken:
                        yield f"{path.relative_to(root).as_posix()}:{number}: /{folder} must not use {name}"


def main(arguments):
    root = Path(arguments[0]) if arguments else Path(__file__).resolve().parent.parent
    problems = list(check(root))
    for problem in problems:
        print(problem)
    print(f"{len(problems)} problems. See CLAUDE.md, section 4" if problems else "All boundaries are kept")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
