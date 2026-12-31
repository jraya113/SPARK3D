# Connect a business system to Spark Vault

A Spark Vault server answers other programs in your network, such as an ERP system, a purchasing tool or a script. They can read files, parts lists, costs and changes, and do everything else that a user may do. This needs a server. A vault in Google Drive has none.

- `spark_vault.py` signs in and sends commands. It needs Python 3.8 or newer and nothing else. The [license](../LICENSE) lets you copy it into your own programs.
- `released_parts.py` is a sample. It writes a table of all released files, and the next time only what was released since then.

```
python3 released_parts.py --server 192.168.1.20:47820 --user erp --fingerprint "0123 4567 ..." --table released.csv
```

## Before you start

1. Add a user of its own for the program under **Users**, such as `erp`. **View and get files** is enough to read. With [folder rights](#rights), it sees only what it needs.
2. Copy the fingerprint from **Server Info**. The server makes its certificate itself, so your program has to compare the SHA-256 of the certificate with the fingerprint before it sends the password. Do not turn the check off without that.
3. Keep the password where others cannot read it. `released_parts.py` takes it from the environment variable `SPARK_VAULT_PASSWORD`, or asks for it.

## Requests

Every command is `POST https://<server>:47820/api/<command>` with a JSON object as the body, and answers with JSON.

- `sign-in` with `user` and `password` answers with a `token`. Send it with all other commands as `Authorization: Bearer <token>`. It ends 12 hours after the last request, or when the server starts again. Then the answer has the status 401: sign in again.
- Status 200 means that it worked. With all others, `error` in the answer says why, in English.
- `about` needs no password. Go on only if `protocol` is 1.
- Do not send the fields `Origin` and `Sec-Fetch-Site`. The server refuses pages of web sites by them.
- After 5 wrong passwords, wait a minute.
- Take fields that you do not know as they are, and do not count on their order. New versions add more.

Times are seconds since 1970, texts are UTF-8, and paths have `/` between the folders. States are 0 In Work, 1 In Review, 2 Released and 3 Obsolete.

## Commands to read

| Command | Sends | Answers with |
| --- | --- | --- |
| `changes` | `after`, `count` up to 1000 | `last` and `changes`: what happened after the change with this number, oldest first |
| `last-change` | | `id`: the number of the newest change |
| `files` | `files`: numbers | The files with `id`, `path`, `version`, `revision`, `state`, `content`, `properties` |
| `files-at` | `paths` | The same, by path |
| `folders` | | All folders with `id`, `parent` and `name` |
| `files-in` | `folder`, 0 for the top | The files directly in it |
| `search` | `text`, empty for all | The files that have all these words |
| `details` | `file` | `file`, `versions`, `uses`, `usedIn`, `history`, and in `releases` the PDF, DXF and STEP files |
| `parts-list` | `file`, and `version` for an older one | `items` and `links`: which item holds which, and how often. The assembly is item 0. In `total`, -1 means that nobody has counted yet |
| `where-used` | `file` | The same, for everything that needs the file |
| `items` | `numbers`, empty for all | `items`: supplier, cost, unit and more of each part number, and `changes` for the workshop |
| `orders`, `order` | `order` for one | The change orders, and one with its files and record |

`GET /content/<content>`, with the token, sends a file. `content` comes from `files` or from `releases`, and is the SHA-256 of the file, so you can check what arrived.

**To follow the vault,** keep the number `last` and ask `changes` again after it, for example once a minute. When `last` stays the same, nothing is new. A change with a `file` tells you to ask `files` for how it is now. `action` and `detail` are for people and can be worded differently in another version, so do not make decisions by them.

## Commands to write

| Command | Sends | Needs the role |
| --- | --- | --- |
| `store-items` | `items`: each with `number`, and `description`, `source` (0 made, 1 bought), `unit`, `supplier`, `supplierNumber`, `cost`, `currency`, `notes` | Editor |
| `add-note` | `file`, `version`, `text` | Viewer |
| `set-state` | `files`, `state`, `comment` | As in the program |
| `add-order`, `add-to-order` | `title` and `reason`; `order` and `files` | Editor |
| `move-order` | `order`, `state` (0 Draft, 1 In Review, 2 Approved, 3 Released), `reason` | As in the program |

`store-items` replaces the whole record of a number, so read it first and send back all fields. The cost is a text with a point, such as `"12.50"`.

The vault writes down each change with the name of the user. The rules of the vault hold for programs too, for example that a second person approves.

## Rights

A program sees and does what its user may. Files in folders without access are missing in the answers, and in parts lists their path is `(no access)`.
