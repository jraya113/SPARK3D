# core/solvers

Out-of-process CalculiX and OpenFOAM solver runners, case generation, progress monitoring, and result ingestion.

- **Solvers**: every solver is an `ISolverBackend` in the `SolverRegistry` ([solver_backend.hpp](include/spark3d/solvers/solver_backend.hpp)). They share jobs, live log lines, cancelling and results. The simulations of the app run through it.

- **Boundary**: Headless C++20; zero Qt headers and zero UI/rendering dependencies.
- **Policy**: Never vendor CalculiX or OpenFOAM sources/binaries; resolve solver executables via `tools-manifest.json`.
