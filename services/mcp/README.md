# services/mcp

Model Context Protocol (MCP) JSON-RPC server exposing SPARK3D document, modeling, meshing, and solver actions as structured tools.

**Status: experimental.** The app does not use this yet; only the tests do.

- **Boundary**: Communicates with `/core` through clean service interfaces without UI coupling.
- **Policy**: C++20, `clang-format`, zero compiler warnings, and unit-tested JSON-RPC handlers.
