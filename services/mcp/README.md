# services/mcp

Model Context Protocol (MCP) JSON-RPC server exposing Spark Designer document, modeling, meshing, and solver actions as structured tools.

The app starts the server under Manage > AI Assistant (`ui/desktop/src/assistant_connection.*`).

`spark3d-connect` (`program/`) is a small program for AI programs that start their servers themselves, such as the Claude desktop app. It passes each message on to the open Spark Designer, and answers with the known list of tools while Spark Designer is closed. The build packs it into `Spark-Designer.mcpb`, an extension that Claude installs.

- **Boundary**: Communicates with `/core` through clean service interfaces without UI coupling.
- **Policy**: C++20, `clang-format`, zero compiler warnings, and unit-tested JSON-RPC handlers.
- **Local use only**: The HTTP transport listens on this computer and needs no token. It refuses requests that carry an `Origin` header (web pages) or a `Host` other than `localhost`, `127.0.0.1` or `[::1]`, and accepts only `POST /mcp` with `Content-Type: application/json`. Any program running on this computer can use it, so do not forward the port to other machines.
- **Tools**: `tools/list` publishes an input schema for every tool, and `tools/call` checks arguments against the same schema. Input that does not fit gets JSON-RPC error `-32602`.
- **Buildings**: The app adds `look_at_building`, `change_building`, `check_building` and `save_building` (`ui/desktop/src/building_tools.cpp`). They work on the building that the open document holds. All steps of one `change_building` are one step for undo, and when one fails, nothing is changed. What they ask of the building is in `core/bim/src/building_requests.cpp`, which needs no window.
- **Files and drawings**: The app adds tools that save, export and draw (`ui/desktop/src/assistant_files.*`). They never open a window, since nobody may be there to answer it, and give the reason instead. They refuse to replace a file without `replace`, and to write to a server other than the one of the open document.
