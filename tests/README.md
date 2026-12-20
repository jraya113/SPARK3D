# tests

GoogleTest regression suite covering headless `/core` geometry, sketch constraints, document transactions, I/O round-trips, meshing bridges, and out-of-process solver runners.

- **Boundary**: Headless tests must compile and run without Qt or a display server.
- **Policy**: Keep test fixtures lightweight; never commit large upstream binaries or solver build outputs.
