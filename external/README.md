# external

Reserved **ONLY** for Git submodules pointing to small, unaltered upstream libraries that are **not** available in `vcpkg`.

## Submodules

| Path | Upstream Repository | Pinned Ref | Purpose & License Boundary |
| --- | --- | --- | --- |
| `external/libslvs` | `https://github.com/solvespace/solvespace.git` | `v3.3` (`30e1c3ac0beb77fe3e098315b1bb662840ddc99a`) | SolveSpace `libslvs` 2D/3D constraint solver (GPLv3 / library target built via isolated `ExternalProject_Add`). Nested submodules `extlib/mimalloc` (and `extlib/eigen` if no system Eigen3) are fetched on build or via `git -C external/libslvs submodule update --init extlib/mimalloc extlib/eigen`. |
| `external/simavr` | `https://github.com/buserror/simavr.git` | `v1.8` (`f44723e8c42431136d5b4de81f789ded56d7e8fa`) | Simulator of AVR microcontrollers (GPLv3). It is C code for GCC, so `core/electronics/avr` builds it into the separate library `spark3d-avr`, on Windows with MinGW-w64. `spark3d-circuit` loads that library when a circuit has a microcontroller. |

## Strict Policy

- **NEVER** copy raw upstream source trees or binaries into this directory.
- **NEVER** add Open CASCADE, VTK, Qt, Gmsh, CalculiX, or OpenFOAM here; manage those strictly via pinned `vcpkg.json` (`builtin-baseline`) and `tools-manifest.json`.
- **NEVER** modify upstream library source code; extend via adapters and subclasses in SPARK3D.
