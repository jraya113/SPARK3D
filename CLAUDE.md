# CLAUDE.md — SPARK3D Engineering & Architecture Rules

This document defines mandatory rules for all human and AI contributors working in the SPARK3D repository. Every rule below is strictly enforced.

## 1. Zero Vendoring of Large Upstream Libraries

- **NEVER** copy, commit, or vendor raw source code, archives/tarballs, or prebuilt binaries for **Open CASCADE (OCCT)**, **VTK**, **Qt**, **Gmsh**, **CalculiX**, or **OpenFOAM** into this Git repository.
- Committing upstream sources or binaries bloats GitHub to gigabytes, breaks reproducible builds, and makes upstream upgrades painful and error-prone.
- Keep `build/`, `vcpkg_installed/`, `toolchains/`, `downloads/`, and all compiled/downloaded artifacts strictly ignored via `.gitignore`.

## 2. Pinned Manifest Dependency Management

- Manage all large open-source dependencies strictly through pinned manifests so any developer or CI runner reproduces the exact build and upgrades with a single version bump:
  - **`vcpkg.json`** with a pinned `builtin-baseline` for C++ libraries (OCCT, VTK, Qt, GoogleTest, etc.).
  - **`tools-manifest.json`** for out-of-process tools, solvers, and toolchains (CalculiX, OpenFOAM, Gmsh SDK/binaries, etc.).
- **`/external`** is strictly reserved for **Git submodules** of small, unaltered upstream libraries that are **not** available in vcpkg. Never place raw copied source trees in `/external`.

## 3. Never Modify Upstream Open-Source Library Source Code

- Treat all upstream open-source libraries as immutable, read-only dependencies.
- **NEVER** patch, fork inline, or edit upstream library source code.
- Extend, adapt, or customize behavior solely through **adapters, wrappers, and subclasses** within SPARK3D's own source tree.

## 4. Strict Separation of Concerns (`/core` Is Headless)

- **`/core` MUST compile with zero Qt headers.** Any `#include <Q...>`, `Qt6::*` linkage, or UI/rendering dependency inside `/core` is strictly prohibited.
- Enforce the unidirectional dependency architecture:
  - `/core` (headless C++ CAD/CAE engine — zero UI dependencies)
  - `/viewport` (unified VTK + OCCT IVtk rendering & ParaView filters; depends on `/core`)
  - `/ui/desktop`, `/ui/tablet`, `/ui/phone`, `/ui/shell`, `/ui/help` (Qt 6 presentation & host layers; depend on `/viewport` and `/core`)
  - `/services/*` (MCP, AI, voice, cloud integrations; communicate through clean interfaces without leaking UI dependencies into `/core`)

## 5. C++20, Formatting, Zero Warnings, and Unit Tests

- **C++20 strictly**: All C++ targets must compile with `CMAKE_CXX_STANDARD 20`, `CMAKE_CXX_STANDARD_REQUIRED ON`, and `CMAKE_CXX_EXTENSIONS OFF`.
- **Formatting**: Format all C++ source and header files with **`clang-format`** before committing.
- **Zero compiler warnings**: Treat warnings as errors in project code (`/W4 /WX` on MSVC; `-Wall -Wextra -Wpedantic -Werror` on GCC/Clang). Include third-party headers as `SYSTEM` so upstream warnings never mask project warnings.
- **Unit tests**: Every feature, bug fix, geometry operation, mesh bridge, solver runner, and service adapter must include **GoogleTest** unit tests in `/tests`.

## 6. No Personal Details

- SPARK3D is public. **NEVER** put a person's name, e-mail address, home folder path or other personal details into the source, commits, pull requests, screenshots or packages.
- `scripts/check_personal_info.py` checks the source on every pull request and every package before it is released. Package releases on GitHub, not on a personal computer.

## Repository Structure

| Path | Purpose | Boundary Rule |
| --- | --- | --- |
| `/core/kernel` | Open CASCADE (OCCT) adapter | Headless; zero Qt headers |
| `/core/package` | The ZIP file that a saved document is, and its description in `FILE_FORMAT.md` | Headless; zero Qt and OCCT headers |
| `/core/materials` | Materials with physical properties and their sources | Headless; zero Qt headers |
| `/core/sketch` | 2D/3D constraint solver adapter | Headless; zero Qt headers |
| `/core/generators` | Gears, shafts, springs, bearings, bolts, frames, pipes and the library of standard parts | Headless; zero Qt headers |
| `/core/inspection` | Draft, undercut and wall thickness of a surface | Headless; zero Qt headers |
| `/core/drawing` | 2D drawing sheets: views, dimensions, notes, title block, DXF | Headless; zero Qt headers |
| `/core/mbd` | Sizes, tolerances, datums and weld symbols on the model, and their check | Headless; zero Qt headers |
| `/core/calculators` | Strength and life of machine parts from a few numbers | Headless; zero Qt headers |
| `/core/recognition` | Finds the features of an imported solid and compares solids | Headless; zero Qt headers |
| `/core/document` | OCAF / parametric feature tree & undo/redo | Headless; zero Qt headers |
| `/core/io` | STEP, IGES, BREP, STL, OBJ, glTF, 3MF, DXF, SVG, 2D/3D PDF | Headless; zero Qt headers |
| `/core/meshedit` | Changes meshes: joins, cuts, hollows, smooths and repairs them, and finds their sections | Headless; zero Qt and OCCT headers |
| `/core/scan` | Finds flat, round and freeform regions in the mesh of a 3D scan, places the scan and compares a model with it | Headless; zero Qt and OCCT headers |
| `/core/connect` | Suggests solids that join chosen faces and go around other bodies | Headless; zero Qt headers |
| `/core/meshing` | Gmsh C++ bridge | Headless; zero Qt headers |
| `/core/solvers` | Out-of-process CalculiX & OpenFOAM runners | Headless; zero Qt headers |
| `/core/electronics` | Electronic devices: KiCad boards, their parts, pins and connections | Headless; zero Qt headers |
| `/core/aircraft` | Airfoils, wings and their airflow (flow5), drone frames, electric motors with propellers, and airplanes and drones in flight | Headless; zero Qt headers |
| `/core/rocketry` | Model rockets: weight, stability, drag, motor files, height estimate | Headless; zero Qt headers |
| `/core/flight` | Moves any aircraft, drone or rocket through the air with JSBSim, and records the flight | Headless; zero Qt headers |
| `/core/simulation` | Studies: loads, supports, CalculiX and OpenFOAM input, results and report | Headless; zero Qt headers |
| `/core/presentation` | Assembly work instructions, sequencer, MBOM/BOP | Headless; zero Qt headers |
| `/viewport` | Unified VTK + OCCT IVtk rendering & ParaView filters | Depends on `/core`; no `/ui` deps |
| `/viewport/render` | Photorealistic pictures: path tracer, material library, lighting | Depends on `/core`; no VTK, Qt or `/ui` |
| `/ui/sheets` | Reads the drawings of files and paints their sheets | Qt 6 Gui only; shared by desktop, tablet and phone |
| `/ui/icons` | Original SVG command icons and their light and dark themes | Qt 6 Gui/Svg only; shared by desktop and tablet |
| `/ui/help` | User manual, help pop-ups of icons and the About window | Qt 6 UI library; shared by desktop and tablet |
| `/ui/desktop` | Autodesk Inventor-style ribbon, model browser, docks | Qt 6 desktop UI layer |
| `/ui/tablet` | Shapr3D-style minimalist touch/stylus floating menus | Qt 6 tablet UI layer |
| `/ui/phone` | Viewer for models, assemblies and drawings on phones and foldables | Qt 6 phone UI layer; reuses parts of the tablet, never depends on `/ui/desktop` |
| `/ui/shell` | Shared Qt 6 host with live Desktop <-> Tablet switch button | Qt 6 host shell |
| `/services/mcp` | Model Context Protocol JSON-RPC server | Clean interface boundary |
| `/services/ai` | Provider-agnostic LLM client (Cloud + Ollama/llama.cpp) | Clean interface boundary |
| `/services/voice` | `ISpeechToTextProvider` (Wispr Flow API + whisper.cpp) | Clean interface boundary |
| `/services/motors` | Looks rocket motors up on ThrustCurve.org | Clean interface boundary |
| `/services/cloud` | S3/MinIO storage, QtKeychain | Clean interface boundary |
| `/services/pdm` | PDM vault, its server (`spark3d-pdm-server`) and the client for it | Clean interface boundary |
| `/designs` | Aircraft to start from, with their authors and licenses | Unchanged design files and `design.json` only |
| `/packaging` | Installers for Windows and Linux, and the app icon | Made by `scripts/make_installer.py`; the tools are pinned, never committed |
| `/external` | Git submodules ONLY for small unaltered libs not in vcpkg | No raw vendored dumps |
| `/tests` | GoogleTest headless geometry, mesh, and solver regression tests | Automated regression suite |

## Pre-Commit Verification Checklist

1. Confirm zero vendored upstream sources, binaries, archives, `build/`, `vcpkg_installed/`, or toolchains are staged (`git status` / `git diff --staged`).
2. Confirm no Qt headers or `Qt6::*` linkage were introduced under `/core`.
3. Confirm any dependency changes are recorded exclusively in pinned manifests (`vcpkg.json` with `builtin-baseline`, or `tools-manifest.json`), or as unaltered Git submodules in `/external` if unavailable in vcpkg.
4. Confirm all modified C++ code targets C++20, is formatted with `clang-format`, and builds with zero warnings.
5. Confirm relevant GoogleTest suites in `/tests` pass.
6. Confirm `python scripts/check_personal_info.py source` finds nothing.
