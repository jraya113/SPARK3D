# services/scripting

Runs scripts in JavaScript that build and change a part, with the engine that Qt already brings.

- `src/model.js` defines what scripts see. It calls the commands of `ModelApi` in `services/automation`, which the MCP server uses too.
- A script reaches nothing but the document: no files, no network and no other programs.
- Run a script on `ICommandSession::Copy()` and take the result over with `Adopt()`. That makes it one undo step, and a script that fails changes nothing.
