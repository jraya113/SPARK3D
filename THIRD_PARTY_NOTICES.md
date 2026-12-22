# Third-party notices

SPARK3D is licensed under GPL-3.0-only (see `LICENSE`). It uses the software below, built from the original source. vcpkg applies the small build patches that are in its recipes at the pinned version. Each item keeps its own license. Release archives contain the license text of every bundled package in the `licenses` folder, including packages that these depend on.

## Linked into the application

| Software | License | Source |
| --- | --- | --- |
| Open CASCADE Technology | LGPL-2.1-only with the OCCT exception | https://github.com/Open-Cascade-SAS/OCCT |
| Qt 6 | LGPL-3.0-only (also offered under GPL and commercial terms) | https://www.qt.io |
| VTK | BSD-3-Clause | https://vtk.org |
| Gmsh | GPL-2.0-or-later | https://gmsh.info |
| SolveSpace libslvs | GPL-3.0-or-later | https://github.com/solvespace/solvespace |
| QtKeychain | BSD-3-Clause | https://github.com/frankosterfeld/qtkeychain |
| lib3mf | BSD-2-Clause | https://github.com/3MFConsortium/lib3mf |
| OpenXLSX | BSD-3-Clause | https://codeberg.org/lars_uffmann/OpenXLSX |
| pugixml (used by OpenXLSX) | MIT | https://github.com/zeux/pugixml |
| miniz (used by OpenXLSX) | MIT | https://github.com/richgel999/miniz |
| JSBSim | LGPL-2.1-or-later | https://github.com/JSBSim-Team/jsbsim |
| SimGear (parts of it are in JSBSim) | GPL-2.0-or-later and LGPL-2.0-or-later, some files public domain | https://gitlab.com/flightgear/simgear |
| GeographicLib (part of JSBSim) | MIT | https://geographiclib.sourceforge.io |
| Expat (used by JSBSim and VTK) | MIT | https://libexpat.github.io |
| libharu | Zlib | https://github.com/libharu/libharu |
| ExprTk | MIT | https://github.com/ArashPartow/exprtk |
| JSON for Modern C++ | MIT | https://github.com/nlohmann/json |
| whisper.cpp and ggml | MIT | https://github.com/ggml-org/whisper.cpp |

Gmsh and libslvs are the reason SPARK3D as a whole is distributed under the GPL.

## Run as separate programs

| Software | License | Source |
| --- | --- | --- |
| CalculiX CrunchiX (`ccx`) | GPL-2.0-or-later | https://github.com/Dhondtguido/CalculiX |
| OpenFOAM | GPL-3.0-or-later | https://www.openfoam.com |
| libdxfrw (`dwg2dxf`) | GPL-2.0-or-later | https://github.com/LibreCAD/libdxfrw |
| flow5, in the program `spark3d-aerodynamics` that comes with SPARK3D | GPL-3.0-or-later | https://github.com/techwinder/flow5 |
| XFoil (its C++ version is part of flow5) | GPL-2.0-or-later | https://github.com/techwinder/flow5 |
| OpenBLAS (used by flow5) | BSD-3-Clause | https://github.com/OpenMathLib/OpenBLAS |

## Used only by the tests

| Software | License | Source |
| --- | --- | --- |
| GoogleTest | BSD-3-Clause | https://github.com/google/googletest |
| Mesa (software OpenGL for test computers without a graphics card) | MIT | https://www.mesa3d.org |

## Credits that licenses ask for

- Portions of this software are copyright © The FreeType Project (https://freetype.org). All rights reserved.
- This software is based in part on the work of the Independent JPEG Group.

## Corresponding source

The exact versions are pinned in `vcpkg.json` (through its `builtin-baseline`), in the submodule under `external/`, and in `tools-manifest.json`. The source of a SPARK3D release is the repository at that release's tag.
