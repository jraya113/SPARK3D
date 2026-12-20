# external

Reserved **ONLY** for Git submodules pointing to small, unaltered upstream libraries that are **not** available in `vcpkg` (or require standalone GPLv2 process isolation).

## Submodules

| Path | Upstream Repository | Pinned Ref | Purpose & License Boundary |
| --- | --- | --- | --- |
| `external/libslvs` | `https://github.com/solvespace/solvespace.git` | `v3.3` (`30e1c3ac0beb77fe3e098315b1bb662840ddc99a`) | SolveSpace `libslvs` 2D/3D constraint solver (GPLv3 / library target built via isolated `ExternalProject_Add`). Nested submodules `extlib/mimalloc` (and `extlib/eigen` if no system Eigen3) are fetched on build or via `git -C external/libslvs submodule update --init extlib/mimalloc extlib/eigen`. |
| `external/libdxfrw` | `https://github.com/LibreCAD/libdxfrw.git` | `d68fb1ed937ad2a74a54f6208277ec10a1b031b0` | LibreCAD `libdxfrw` 2D DXF/DWG import/export. Although `libdxfrw` exists in `vcpkg`, it is kept as a standalone submodule configured to build the isolated GPLv2 CLI helper (`dwg2dxf`) invoked out-of-process by `/core/io`. |

## Strict Policy

- **NEVER** copy raw upstream source trees or binaries into this directory.
- **NEVER** add Open CASCADE, VTK, Qt, Gmsh, CalculiX, or OpenFOAM here; manage those strictly via pinned `vcpkg.json` (`builtin-baseline`) and `tools-manifest.json`.
- **NEVER** modify upstream library source code; extend via adapters and subclasses in SPARK3D.
