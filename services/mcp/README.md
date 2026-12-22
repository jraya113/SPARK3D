# services/mcp

Model Context Protocol (MCP) JSON-RPC server exposing SPARK3D document, modeling, meshing, and solver actions as structured tools.

**Status: experimental.** The app does not use this yet; only the tests do.

- **Boundary**: Communicates with `/core` through clean service interfaces without UI coupling.
- **Policy**: C++20, `clang-format`, zero compiler warnings, and unit-tested JSON-RPC handlers.
- **Local use only**: The HTTP transport listens on this computer and needs no token. It refuses requests that carry an `Origin` header (web pages) or a `Host` other than `localhost`, `127.0.0.1` or `[::1]`, and accepts only `POST /mcp` with `Content-Type: application/json`. Any program running on this computer can use it, so do not forward the port to other machines.
- **Tools**: `tools/list` publishes an input schema for every tool, and `tools/call` checks arguments against the same schema. Input that does not fit gets JSON-RPC error `-32602`.
