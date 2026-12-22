# core/meshing

Gmsh C++ bridge for surface and volume mesh generation, refinement controls, and quality metrics.

**Status: experimental.** The app does not use this yet; only the tests do.

- **Boundary**: Headless C++20; zero Qt headers and zero UI/rendering dependencies.
- **Policy**: Never vendor or modify Gmsh source; manage Gmsh via pinned manifests and wrap its API here.
