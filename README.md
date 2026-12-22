# SPARK3D

Modular C++20 CAD/CAE platform with a headless geometry and simulation engine, unified VTK + Open CASCADE viewport, switchable Desktop/Tablet Qt 6 UI, and AI/MCP/cloud services.

See [CLAUDE.md](CLAUDE.md) for mandatory engineering, architecture, and dependency governance rules.

## Repository Layout

```text
/core               Headless C++ CAD/CAE engine (zero Qt dependencies)
  /kernel           Open CASCADE (OCCT) adapter
  /sketch           2D/3D constraint solver adapter
  /document         OCAF / parametric feature tree & undo/redo
  /io               STEP, IGES, BREP, STL, OBJ, glTF, 3MF, DXF, SVG, 2D/3D PDF
  /meshing          Gmsh C++ bridge
  /solvers          Out-of-process CalculiX & OpenFOAM runners
  /presentation     Assembly work instructions, sequencer, MBOM/BOP
/viewport           Unified VTK + OCCT IVtk rendering & ParaView filters
/ui
  /desktop          Autodesk Inventor-style ribbon, model browser, docks
  /tablet           Shapr3D-style minimalist touch/stylus floating menus
  /shell            Shared Qt 6 host with live Desktop <-> Tablet switch button
/services
  /mcp              Model Context Protocol JSON-RPC server
  /ai               Provider-agnostic LLM client (Cloud + Ollama/llama.cpp)
  /voice            ISpeechToTextProvider (Wispr Flow API + whisper.cpp)
  /cloud            S3/MinIO storage, QtKeychain, Docker remote solver client
/external           Git submodules ONLY for small unaltered upstream libs not in vcpkg
/tests              GoogleTest headless geometry, mesh, and solver regression tests
```

## License

SPARK3D is licensed under the [GNU General Public License, version 3](LICENSE). The libraries and tools it uses keep their own licenses, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Dependency Policy

No raw upstream source code or binaries for Open CASCADE, VTK, Qt, Gmsh, CalculiX, or OpenFOAM are committed to this repository. Dependencies are managed strictly through pinned manifests:

- `vcpkg.json` (with a pinned `builtin-baseline`) for C++ library dependencies.
- `tools-manifest.json` for external solvers, toolchains, and out-of-process tools.
- `/external` strictly for Git submodules of small, unaltered upstream libraries not available in vcpkg.
