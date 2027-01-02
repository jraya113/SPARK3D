# Add-on kit

Everything that is needed to write an add-on for Spark Designer that is a program of its own.

- `cpp/include` has two header files for C++. They need nothing but the standard library.
- `python/spark3d_addon.py` is the same for Python. Put a copy into the folder of your add-on.
- `samples/body-table`, in C++, lists the bodies in a panel, saves them as a table and adds a block. Its `CMakeLists.txt` says how to build it and use it.
- `samples/blocks-from-table`, in Python, reads a table and builds from it.
- `vault` is for something else: programs that talk to a Spark Vault server, such as an ERP system. It has a [description](vault/README.md), a file for Python and a sample.

The manual says what belongs into `addon.json` and which functions an add-on can call, under "Addons tab". Small add-ons need none of this: scripts in JavaScript are enough for commands that only build features.

An add-on runs beside Spark Designer and not inside it. A fault in it stops only the add-on. But it has all rights of the person who uses it, like every program that they start, so Spark Designer asks for trust first.

## License

Spark Designer is under the GNU General Public License, version 3, but this folder is under the [MIT license](LICENSE). So you can copy its files into your add-on, change them, and give away or sell the add-on under a license of your choice. Keep the license text with the files that you copy. If you put other parts of Spark Designer into your add-on, the license of Spark Designer counts for them.

## Messages, for other languages

Spark Designer starts the program with its first command, in the folder of the add-on. They exchange messages through the standard input and output of the program, as [JSON-RPC 2.0](https://www.jsonrpc.org/specification): one JSON object in each line, in UTF-8, with `\n` at the end and nowhere else. Spark Designer ignores other lines, and what comes on the standard error output, but shows the last line when the program ends with a fault.

Spark Designer sends these:

| `method` | `params` | Answer |
| --- | --- | --- |
| `start` | `api`, `version` of Spark Designer | Needed. Comes first and once |
| `run` | `command`, `values` with the answers to its fields | Needed when the command is done |
| `press` | `panel`, `button`, `values` of the panel | Needed when it is done |
| `changed` | `what`: `document` or `selection` | None, because it has no `id` |

The answer has the same `id`, and either a `result`, whose content does not matter, or an `error` with a `message` for the person. After an error the document stays as it was. While Spark Designer waits for an answer, the person can do nothing but stop the add-on. So open windows of your own only after the answer.

The program calls functions of Spark Designer in the same way, at any time, with the name of the function as `method` and its arguments as `params`:

```
{"jsonrpc": "2.0", "id": 1, "method": "model.add_feature", "params": {"type": "Box", "dx": 60, "dy": 40, "dz": 4}}
```

Other messages can come before the answer, such as `changed`. When the input ends, the add-on was switched off or Spark Designer closes, and the program has to end within two seconds.
