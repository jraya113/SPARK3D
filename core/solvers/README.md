# core/solvers

Out-of-process CalculiX and OpenFOAM solver runners, case generation, progress monitoring, and result ingestion.

- **Boundary**: Headless C++20; zero Qt headers and zero UI/rendering dependencies.
- **Policy**: Never vendor CalculiX or OpenFOAM sources/binaries; resolve solver executables via `tools-manifest.json`.
