# Third-party notices

Spark Designer is licensed under GPL-3.0-only (see `LICENSE`). It uses the software below, built from the original source, except where a line says otherwise. vcpkg applies the small build patches that are in its recipes at the pinned version. Each item keeps its own license. Release archives contain the license text of every bundled package in the `licenses` folder, including packages that these depend on.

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
| Manifold | Apache-2.0 | https://github.com/elalish/manifold |
| Clipper2 (used by Manifold) | BSL-1.0 | https://github.com/AngusJohnson/Clipper2 |
| CGAL (its headers) | GPL-3.0-or-later and LGPL-3.0-or-later, some files BSL-1.0 or MIT | https://github.com/CGAL/cgal |
| Boost (used by CGAL) | BSL-1.0 | https://www.boost.org |
| JSBSim | LGPL-2.1-or-later | https://github.com/JSBSim-Team/jsbsim |
| SimGear (parts of it are in JSBSim) | GPL-2.0-or-later and LGPL-2.0-or-later, some files public domain | https://gitlab.com/flightgear/simgear |
| GeographicLib (part of JSBSim) | MIT | https://geographiclib.sourceforge.io |
| Expat (used by VTK and other libraries) | MIT | https://libexpat.github.io |
| Embree | Apache-2.0 | https://github.com/RenderKit/embree |
| Open Image Denoise (`oidn`), as published by Intel | Apache-2.0 | https://github.com/RenderKit/oidn |
| oneTBB (part of Open Image Denoise, and used by other libraries) | Apache-2.0 | https://github.com/uxlfoundation/oneTBB |
| libharu | Zlib | https://github.com/libharu/libharu |
| Poppler (`poppler`), for previews of PDF files. Parts of it come from Xpdf | GPL-2.0-or-later | https://poppler.freedesktop.org |
| OpenJPEG (used by Poppler) | BSD-2-Clause | https://www.openjpeg.org |
| libiconv (used by Poppler on Windows and Android) | LGPL-2.1-or-later | https://www.gnu.org/software/libiconv/ |
| libtiff (used by Poppler and VTK) | libtiff | https://libtiff.gitlab.io/libtiff/ |
| OpenSSL | Apache-2.0 | https://www.openssl.org |
| sentry-native (writes crash reports, sends nothing) | MIT | https://github.com/getsentry/sentry-native |
| Crashpad and mini_chromium (part of sentry-native) | Apache-2.0, BSD-3-Clause | https://chromium.googlesource.com/crashpad/crashpad |
| curl and libunwind (used by sentry-native on Linux) | curl, MIT | https://curl.se, https://github.com/libunwind/libunwind |
| Project Chrono (`chronoengine`), for motion studies and Free Mode | BSD-3-Clause | https://github.com/projectchrono/chrono |
| Bullet, the parts of it that are in Project Chrono | Zlib | https://github.com/bulletphysics/bullet3 |
| Eigen (used by Project Chrono) | MPL-2.0 | https://gitlab.com/libeigen/eigen |
| V-HACD (`v-hacd`) | BSD-3-Clause | https://github.com/kmammou/v-hacd |
| SQLite (`sqlite3`) | Public domain | https://sqlite.org |
| ExprTk | MIT | https://github.com/ArashPartow/exprtk |
| JSON for Modern C++ | MIT | https://github.com/nlohmann/json |
| zlib | Zlib | https://www.zlib.net |
| whisper.cpp and ggml | MIT | https://github.com/ggml-org/whisper.cpp |

Gmsh, libslvs and CGAL are the reason Spark Designer as a whole is distributed under the GPL.

## Designs that come with the application

These are works of their own beside the program, in the folder `designs`. The files are unchanged copies, and `design.json` names their exact version.

| Design | Made by | License | Source |
| --- | --- | --- | --- |
| Apex, a drone frame from frameworx | w0rxbend | CERN-OHL-S-2.0 | https://github.com/w0rxbend/frameworx |
| OpenFrame-5F, a drone frame | OpenDrone | CERN-OHL-S-2.0 | https://github.com/OpenDrone-hw/OpenFrame-5F |
| Peregrine, a drone with wings | Quality3Ds | CC-BY-SA-4.0 (https://creativecommons.org/licenses/by-sa/4.0/) | https://github.com/Bennyco86/peregrine-vtol |

## Methods rewritten for Spark Designer

| Software | License | Source |
| --- | --- | --- |
| OpenRocket (rocket stability and drag in `core/rocketry`, reading of its designs in `core/document`), Copyright (C) 2007-2025 Sampo Niskanen and others | GPL-3.0-or-later | https://github.com/openrocket/openrocket |
| InventCraft (layout of kitchen units and cabinets, sizes of fans, in `core/trade`), Copyright (c) 2026 SIA IITEG | MIT | https://github.com/Artis-98/inventcraft |
| Gridfinity (the sizes of its grid, bins and baseplates, in `core/trade`), by Zack Freedman | MIT | https://gridfinity.xyz |

## Data that comes with the application

| Software | License | Source |
| --- | --- | --- |
| Rocket parts in `ui/desktop/data/rocket_parts.csv`, taken from the OpenRocket parts database and converted to one table. Copyright 2014-2022 Dave Cook, Stephen J. Heilman and others | Apache-2.0 | https://github.com/openrocket/openrocket-database |
| Whisper speech model `small.en`, converted for whisper.cpp. Copyright (c) 2022 OpenAI | MIT | https://huggingface.co/ggerganov/whisper.cpp |
| Motor thrust data in `ui/desktop/data/motors.eng`, only files that ThrustCurve.org marks as public domain | Public domain | https://www.thrustcurve.org |

## Run as separate programs

| Software | License | Source |
| --- | --- | --- |
| ngspice (`ngspice`, on Linux `libngspice`), in the program `spark3d-circuit` that comes with Spark Designer | BSD-3-Clause, with parts under LGPL-2.0-or-later, MPL-2.0 and MIT | https://ngspice.sourceforge.io |
| simavr, in the library `spark3d-avr` that `spark3d-circuit` loads | GPL-3.0-or-later | https://github.com/buserror/simavr |
| Renode, installed by the user | MIT | https://renode.io |
| android-openssl: OpenSSL 3.1.8 built for Android by KDAB, only in the Android app | Apache-2.0 | https://github.com/KDAB/android_openssl |
| rp2040js, which comes with Spark Designer. Copyright (c) 2021 Uri Shaked | MIT | https://github.com/wokwi/rp2040js |
| Python, installed by the user, which runs programs of a Raspberry Pi | PSF-2.0 | https://www.python.org |
| Node.js, installed by the user, which runs rp2040js | MIT, with parts under other licenses | https://nodejs.org |
| esp32sim, in the library `spark3d-esp32` that `spark3d-circuit` loads | MIT | https://github.com/mikroverk/esp32sim |
| Start programs of the ESP32 chips (esp-rom-elfs), unchanged, which come with Spark Designer. Copyright Espressif Systems | Apache-2.0 | https://github.com/espressif/esp-rom-elfs |
| CalculiX CrunchiX (`ccx`), which comes with Spark Designer for Windows and Linux, built by this project. Copyright (C) 1998-2026 Guido Dhondt | GPL-2.0-only | https://github.com/Dhondtguido/CalculiX |
| SPOOLES, arpack-ng and LAPACK, parts of that `ccx` | Public domain (SPOOLES) and BSD-3-Clause (arpack-ng and LAPACK) | https://github.com/opencollab/arpack-ng and https://github.com/Reference-LAPACK/lapack |
| Runtime libraries of GCC, and on Windows of MinGW-w64, parts of that `ccx` | GPL-3.0-or-later with the GCC Runtime Library Exception, LGPL-2.1-or-later (libquadmath, only on Windows), and the licenses in `licenses/calculix` | https://gcc.gnu.org and https://www.mingw-w64.org |
| type2-runtime of the AppImage project, unchanged, which starts the AppImages of Spark Designer and Spark Vault, with libfuse, squashfuse, musl, zlib, zstd and mimalloc in it. Their licenses are in `licenses/appimage-runtime.txt` | MIT, LGPL-2.1-only (libfuse), BSD-2-Clause (squashfuse), and others | https://github.com/AppImage/type2-runtime |
| xcb-util with its parts cursor, image, keysyms, renderutil and wm, libxkbcommon, and the parts xinput, xkb and shape of libxcb, from Ubuntu 24.04, only in the AppImages. Their licenses are in `licenses/appimage-libraries` | MIT and similar | https://xcb.freedesktop.org and https://xkbcommon.org |
| OpenFOAM | GPL-3.0-or-later | https://www.openfoam.com |
| LibreDWG (`libredwg`), in the program `spark3d-dwg` that comes with Spark Designer | GPL-3.0-or-later | https://github.com/LibreDWG/libredwg |
| cadmpeg, unchanged, which comes with Spark Designer and reads parts of SolidWorks and Inventor. The licenses of its libraries are in `licenses/cadmpeg-parts.txt` | Apache-2.0 | https://github.com/cadmpeg/cadmpeg |
| libdxfrw (`dwg2dxf`) | GPL-2.0-or-later | https://github.com/LibreCAD/libdxfrw |
| KiCad 10, which comes with Spark Designer for Windows and Linux as unchanged programs of their own. Copyright (C) The KiCad Developers | GPL-3.0-or-later; the software inside it has the licenses in `licenses/kicad` | https://www.kicad.org |
| KiCad's libraries of symbols, footprints and 3D models, which come with it unchanged. By the KiCad library contributors | CC-BY-SA-4.0 with an exception for designs that use them | https://www.kicad.org/libraries/license/ |
| SparkFun KiCad Libraries, symbols, footprints and 3D models, which come with Spark Designer unchanged. By SparkFun Electronics | CC-BY-4.0 | https://github.com/sparkfun/SparkFun-KiCad-Libraries |
| Espressif KiCad Libraries, symbols, footprints and 3D models, which come with Spark Designer. Changed: the footprints look for their 3D models in the folder of Spark Designer. By Espressif Systems | CC-BY-SA-4.0 with an exception for designs that use them | https://github.com/espressif/kicad-libraries |
| flow5, in the program `spark3d-aerodynamics` that comes with Spark Designer | GPL-3.0-or-later | https://github.com/techwinder/flow5 |
| XFoil (its C++ version is part of flow5) | GPL-2.0-or-later | https://github.com/techwinder/flow5 |
| OpenBLAS (used by flow5) | BSD-3-Clause | https://github.com/OpenMathLib/OpenBLAS |

## Values of the materials

The physical properties in `core/materials/data/materials.csv` come from the open data below. The `source` column of each material names its sources. The values were converted to common units, rounded, and corrected or left out where they contradicted each other.

| Data | License | Source |
| --- | --- | --- |
| FreeCAD material cards. The authors are named in each card. | LGPL-2.0-or-later, LGPL-2.1-or-later, CC-BY-3.0, CC-BY-4.0 or CC-BY-SA-4.0, as each card says | https://github.com/FreeCAD/FreeCAD |
| Wikipedia, articles on alloys, plastics and ceramics, by their contributors | CC-BY-SA-4.0 | https://en.wikipedia.org |
| Wood Handbook (FPL-GTR-282), as collected by xylarium | Public domain, Apache-2.0 | https://github.com/mark-brannan/xylarium |
| Blueprints (values of the Eurocodes) | MIT | https://github.com/Blueprints-org/blueprints |
| pymatgen, table of the elements | MIT | https://github.com/materialsproject/pymatgen |
| ht, building and insulation materials | MIT | https://github.com/CalebBell/ht |
| Elmer FEM material library | GPL-2.0-or-later | https://github.com/ElmerCSC/elmerfem |
| OpenRocket, material database | GPL-3.0-or-later | https://github.com/openrocket/openrocket |
| PyNE, Compendium of Material Composition Data of PNNL | BSD-2-Clause | https://github.com/pyne/pyne |
| Ultimaker generic materials | CC0-1.0 | https://github.com/Ultimaker/fdm_materials |
| MIL-HDBK-5J, Metallic Materials and Elements for Aerospace Vehicle Structures, U.S. Department of Defense, 2003 | Public domain | https://everyspec.com/MIL-HDBK/MIL-HDBK-0001-0099/MIL_HDBK_5J_139/ |
| MIL-HDBK-700A, Plastics, U.S. Department of Defense, 1975 | Public domain | https://everyspec.com/MIL-HDBK/MIL-HDBK-0700-0799/ |
| Wood Handbook (FPL-GTR-190), elastic ratios and heat equations, U.S. Forest Products Laboratory, 2010 | Public domain | https://www.fpl.fs.usda.gov/documnts/fplgtr/fplgtr190/ |
| metku, heat values of EN 1993-1-2 | MIT | https://github.com/kuisidu/metku |
| AgentCAD materials library, values from data sheets and standards | Apache-2.0 | https://github.com/n3r/AgentCAD |
| solidcraft material cards, values from data sheets | MIT or Apache-2.0 | https://github.com/tangency-labs/solidcraft |
| mendeleev, table of the elements | MIT | https://github.com/lmmentel/mendeleev |

Creative Commons allows using CC-BY-SA-4.0 material under GPL-3.0.

## In the installer for Windows

| Software | License | Source |
| --- | --- | --- |
| NSIS, which makes the installer and is part of it, but not of the application | Zlib, its LZMA compression CPL-1.0 with an exception for installers | https://nsis.sourceforge.io |

## Used only by the tests

| Software | License | Source |
| --- | --- | --- |
| GoogleTest | BSD-3-Clause | https://github.com/google/googletest |
| Mesa (software OpenGL for test computers without a graphics card) | MIT | https://www.mesa3d.org |

## Credits that licenses ask for

- Portions of this software are copyright © The FreeType Project (https://freetype.org). All rights reserved.
- This software is based in part on the work of the Independent JPEG Group.

## Corresponding source

The exact versions are pinned in `vcpkg.json` (through its `builtin-baseline`), in the submodule under `external/`, and in `tools-manifest.json`. The source of a Spark Designer release is the repository at that release's tag.

## In Spark Vault

The program Spark Vault has fewer functions than Spark Designer. Of the software and methods above, it contains these, together with the values of the materials. Its About window reads this list.

Open CASCADE Technology; Qt 6; VTK; Gmsh; SolveSpace libslvs; QtKeychain; lib3mf; OpenXLSX; pugixml; miniz; Manifold; Clipper2; CGAL; Boost; Expat; Embree; Open Image Denoise; oneTBB; libharu; Poppler; OpenJPEG; libiconv; libtiff; OpenSSL; SQLite; ExprTk; JSON for Modern C++; zlib; OpenRocket (rocket; android-openssl; type2-runtime; xcb-util
