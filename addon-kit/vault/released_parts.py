"""Writes the released files of a Spark Vault to a table, such as for an ERP system. The first run writes all of
them, and each later one only those that were released since the last. MIT license, see ../LICENSE."""

import argparse
import csv
import getpass
import os
import sys

from spark_vault import SparkVault, VaultError

RELEASED = 2
COLUMNS = ["Path", "Part number", "Title", "Material", "Revision", "Version", "Supplier", "Cost", "Currency"]


def released_files(vault, after):
    """The released files that have changed after this number, and the number for the next time."""
    if after == 0:
        last = vault.ask("last-change")["id"]  # First, so that nothing is missed between the two
        return [file for file in vault.ask("search", text="") if file["state"] == RELEASED], last
    changes, last = vault.changes(after)
    numbers = sorted({change["file"] for change in changes if change["file"] != 0})
    files = vault.ask("files", files=numbers) if numbers else []
    return [file for file in files if file["state"] == RELEASED and not file["deleted"]], last


def lines(vault, files):
    numbers = sorted({file["properties"].get("Part number", "") for file in files} - {""})
    items = {item["number"]: item for item in vault.ask("items", numbers=numbers)["items"]} if numbers else {}
    for file in files:
        about = file["properties"]
        item = items.get(about.get("Part number"), {})
        yield [file["path"], about.get("Part number", ""), about.get("Title", ""), about.get("Material", ""), file["revision"], file["version"],
               item.get("supplier", ""), item.get("cost", ""), item.get("currency", "")]


def main():
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("--server", required=True, help="such as 192.168.1.20:47820")
    options.add_argument("--fingerprint", required=True, help="from Server Info in Spark Vault")
    options.add_argument("--user", required=True)
    options.add_argument("--table", required=True, help="the file to write")
    wanted = options.parse_args()
    password = os.environ.get("SPARK_VAULT_PASSWORD") or getpass.getpass("Password: ")
    marker = wanted.table + ".last"  # Remembers how far the last run came
    after = 0
    if os.path.exists(marker):
        with open(marker, encoding="utf-8") as file:
            after = int(file.read())
    try:
        vault = SparkVault(wanted.server, wanted.fingerprint, wanted.user, password)
        files, last = released_files(vault, after)
        table = list(lines(vault, files))
    except VaultError as problem:
        sys.exit(str(problem))
    with open(wanted.table, "w", newline="", encoding="utf-8-sig") as file:
        writer = csv.writer(file)
        writer.writerow(COLUMNS)
        writer.writerows(table)
    with open(marker, "w", encoding="utf-8") as file:
        file.write(str(last))
    print(f"{vault.name}: {len(table)} released files")


if __name__ == "__main__":
    main()
