# A vault in Google Drive

A vault without a server is a folder in a Google Drive. The folder has these private labels (`appProperties`):

| Label | Value |
| --- | --- |
| `spark3dVault` | `1`, the version of this format |
| `first` | The ID of the first entry |

All files lie directly in the folder, and none of them ever changes. Do not rename, move or delete them by hand.

## Entries

An entry is a small JSON file with the label `spark3d` = `entry`. Its name is its number, such as `00000001.json`.

| Field | Meaning |
| --- | --- |
| `format` | 6. A program that does not know the number must not go on. See [Formats](#formats) |
| `number` | 1 for the first entry, then one more each time |
| `next` | The ID that the next entry will have. It comes from Google (`files.generateIds`) |
| `nonce` | A random text, so that a device recognizes its own entry when the answer of Google was lost |
| `time` | Seconds since 1970, from the device that made the entry |
| `user`, `computer` | Who made it, and on which device |
| `command`, `request` | What was done, in the words of the Spark Vault server (`src/commands.cpp`). The first entry has the command `create` with the `name` and the `id` of the vault |
| `contents` | For each content that is new to the vault: its SHA-256, with the `id` and the `size` of its file |
| `last` | The number of the newest line in the history of the vault afterwards. Every copy must arrive at the same one |

A device repeats the commands one after the other in a database of its own, which has the same tables as the vault of a
server. To change something, it reads all entries, tries the command in its database, and makes the next entry with the
reserved ID. Google Drive refuses a second file with the same ID (409). The device that was refused undoes its change,
reads the new entry and tries again.

What a command does must therefore stay the same in all later versions of Spark Designer. When it has to change, raise `format`
for new entries and keep the old way for old entries.

## Formats

The label `spark3dVault` stays `1`, because the files and labels are the same in all formats. Each entry is repeated with
the rules of its own `format` (`kRules` in `vault.hpp`).

| Format | What changed |
| --- | --- |
| 1 | The first one |
| 2 | A check-in, roll-back or restore that would make an assembly contain itself is refused. A release fixes the version of each part, and a version that was released before is released again as a new one. The command `follow` sets which version of a part an assembly takes. `commit` can hold how often an assembly uses each part |
| 3 | The command `give-up` names the IDs of contents that are deleted next. No later entry may use them. `replace-contents` puts new files in the place of contents that were damaged or missing: `contents` of its entry replaces what earlier entries said |
| 4 | Change orders: `add-order`, `rewrite-order`, `add-to-order`, `take-from-order`, `keep-old-version` and `move-order`. A file in an open order is not released, revised or deleted on its own. Changes of a state and new revisions also go into a record, where each line holds the hash of the line before |
| 5 | Branches: `start-branch`, `add-to-branch`, `take-over` and `drop-branch`. A file in an open branch is not released. The contents of a branch are those of the main files, so nothing is sent twice |
| 6 | `change-settings` sets how part numbers look and which files a release makes, and `take-numbers` gives part numbers. A release waits for its PDF, DXF and STEP files, which `store-release-files` names. `commit` can hold a small picture of each file |
| 7 | Comments on versions: `add-note` and `finish-note`. `change-settings` can also set rules for reviews. An entry has this format only when it is about one of these, so a vault without them stays readable for older versions |
| 8 | Records of part numbers and changed lists for the workshop: `store-items`, `remove-items` and `change-list`. Again only entries with these commands have this format |
| 9 | Archived folders and states with names of the vault: `set-archived` and `set-stage`. `change-settings` can hold these states and more patterns for part numbers, and the user whose computer makes the files of all releases (`maker`), and `take-numbers` the `pattern` to use. Again only entries with one of these have this format |
| 10 | `change-annotation-rules` keeps the rules by which the company annotates its parts: `rules` has the texts of their files, and `before` those that they replace. Only entries with this command have this format |

A device with an older version of Spark Designer stops at the first entry of a format that it does not know, and asks for an update.

## Contents

Every version of a file is one file with the label `spark3d` = `content`. Its name is its SHA-256. A content that no entry
names was sent before a check-in that did not come to its end. It does no harm. **Clean Up** in Spark Designer puts it into the bin
once it is 7 days old: first comes the entry `give-up`, then the files go. A device that still wanted to name one of them
sees the entry, and has to send the file again.
