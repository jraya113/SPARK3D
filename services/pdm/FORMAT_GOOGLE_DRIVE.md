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
| `format` | 1. A program that does not know the number must not go on |
| `number` | 1 for the first entry, then one more each time |
| `next` | The ID that the next entry will have. It comes from Google (`files.generateIds`) |
| `nonce` | A random text, so that a device recognizes its own entry when the answer of Google was lost |
| `time` | Seconds since 1970, from the device that made the entry |
| `user`, `computer` | Who made it, and on which device |
| `command`, `request` | What was done, in the words of the PDM server (`src/commands.cpp`). The first entry has the command `create` with the `name` and the `id` of the vault |
| `contents` | For each content that is new to the vault: its SHA-256, with the `id` and the `size` of its file |
| `last` | The number of the newest line in the history of the vault afterwards. Every copy must arrive at the same one |

A device repeats the commands one after the other in a database of its own, which has the same tables as the vault of a
server. To change something, it reads all entries, tries the command in its database, and makes the next entry with the
reserved ID. Google Drive refuses a second file with the same ID (409). The device that was refused undoes its change,
reads the new entry and tries again.

What a command does must therefore stay the same in all later versions of SPARK3D. When it has to change, raise `format`
for new entries and keep the old way for old entries.

## Contents

Every version of a file is one file with the label `spark3d` = `content`. Its name is its SHA-256. A content that no entry
names was sent before a check-in that did not come to its end. It does no harm.
