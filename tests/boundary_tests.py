"""Tests scripts/check_boundaries.py, and that this repository keeps its boundaries."""

import importlib.util
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("check_boundaries", ROOT / "scripts" / "check_boundaries.py")
boundaries = importlib.util.module_from_spec(spec)
spec.loader.exec_module(boundaries)


class BoundaryTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for rule in boundaries.RULES:
            (self.root / rule).mkdir(parents=True, exist_ok=True)

    def problems(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        found = list(boundaries.check(self.root))
        path.unlink()
        return found

    def test_finds_forbidden_headers(self):
        for name, header in (
                ("core/io/src/a.cpp", "<QString>"), ("core/io/src/a.cpp", "<QtCore/QString>"),
                ("core/io/src/a.cpp", '"qglobal.h"'), ("core/io/src/a.cpp", '"spark3d/ui/shell/a.hpp"'),
                ("core/process/src/a.cpp", "<TopoDS_Shape.hxx>"),
                ("core/package/src/a.cpp", "<Standard_Failure.hxx>"),
                ("core/machining/src/a.cpp", "<gp_Pnt.hxx>"),
                ("core/meshedit/src/a.cpp", "<Poly_Triangulation.hxx>"),
                ("core/scan/include/a.hpp", "<Geom_Plane.hxx>"),
                ("viewport/src/a.cpp", '"spark3d/ui/desktop/a.hpp"'),
                ("viewport/render/src/a.cpp", "<QImage>"), ("viewport/render/src/a.cpp", "<vtkActor.h>"),
                ("ui/desktop/src/a.cpp", "<BRep_Tool.hxx>"), ("ui/sheets/src/a.cpp", "<gp_Pnt.hxx>"),
                ("ui/tablet/src/a.cpp", '"spark3d/ui/desktop/a.hpp"'),
                ("ui/phone/src/a.cpp", '"../../desktop/src/a.hpp"'),
                ("services/mcp/src/a.cpp", "<QObject>"), ("services/automation/src/a.cpp", "<QObject>"),
                ("services/voice/src/a.cpp", "<QObject>"), ("services/plugins/src/a.cpp", "<QObject>")):
            with self.subTest(name=name, header=header):
                self.assertEqual(len(self.problems(name, f"#pragma once\n  # include {header}\n")), 1)

    def test_finds_forbidden_libraries(self):
        for name, line in (
                ("core/io/CMakeLists.txt", "Qt6::Core"), ("core/CMakeLists.txt", "find_package(Qt6 REQUIRED)"),
                ("core/scan/CMakeLists.txt", "TKernel"), ("ui/desktop/CMakeLists.txt", "TKBRep"),
                ("viewport/CMakeLists.txt", "spark3d::ui_icons"), ("viewport/render/CMakeLists.txt", "VTK::CommonCore"),
                ("ui/phone/CMakeLists.txt", "spark3d::ui_desktop"), ("ui/tablet/CMakeLists.txt", "spark3d::ui_widgets"), ("services/mcp/CMakeLists.txt", "Qt6::Network")):
            with self.subTest(name=name, line=line):
                self.assertEqual(len(self.problems(name, line + "\n")), 1)

    def test_allows_what_the_rules_allow(self):
        for name, text in (
                ("core/io/src/a.cpp", "#include <Quantity_Color.hxx>\n#include <queue>\n"),
                ("core/scan/src/a.cpp", "// #include <TopoDS_Shape.hxx>\n#include <CGAL/Kernel.h>\n"),
                ("core/io/CMakeLists.txt", "# No Qt6::Core here\nTKernel\n"),
                ("core/flight/CMakeLists.txt", 'RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/ui/shell"\n'),
                ("viewport/src/a.cpp", "#include <QWidget>\n#include <vtkActor.h>\n#include <TopoDS_Shape.hxx>\n"),
                ("ui/phone/src/a.cpp", '#include "spark3d/ui/tablet/a.hpp"\n#include <QGuiApplication>\n'),
                ("ui/shell/src/a.cpp", '#include "spark3d/ui/desktop/a.hpp"\n'),
                ("services/pdm/src/a.cpp", "#include <QObject>\n"),
                ("core/io/README.md", "#include <QString>\n")):
            with self.subTest(name=name):
                self.assertEqual(self.problems(name, text), [])

    def test_says_where_the_problem_is(self):
        self.assertEqual(self.problems("core/io/src/a.cpp", "\n#include <QString>\n"),
                         ["core/io/src/a.cpp:2: /core must not use Qt"])

    def test_a_missing_folder_is_a_problem(self):
        (self.root / "services/voice").rmdir()
        self.assertEqual(len(list(boundaries.check(self.root))), 1)

    def test_this_repository_keeps_its_boundaries(self):
        self.assertEqual(list(boundaries.check(ROOT)), [])


if __name__ == "__main__":
    unittest.main()
