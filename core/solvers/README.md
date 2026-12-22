# core/solvers

Out-of-process CalculiX and OpenFOAM solver runners, case generation, progress monitoring, and result ingestion.

**Status: experimental.** The app does not use this yet; only the tests do.

- **Boundary**: Headless C++20; zero Qt headers and zero UI/rendering dependencies.
- **Policy**: Never vendor CalculiX or OpenFOAM sources/binaries; resolve solver executables via `tools-manifest.json`.
