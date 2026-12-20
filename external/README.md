# external

Reserved **ONLY** for Git submodules pointing to small, unaltered upstream libraries that are **not** available in `vcpkg`.

- **NEVER** copy raw upstream source trees or binaries into this directory.
- **NEVER** add Open CASCADE, VTK, Qt, Gmsh, CalculiX, or OpenFOAM here; manage those strictly via pinned `vcpkg.json` (`builtin-baseline`) and `tools-manifest.json`.
- **NEVER** modify upstream library source code; extend via adapters and subclasses in SPARK3D.
