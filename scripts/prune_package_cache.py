#!/usr/bin/env python3
"""Deletes the built packages that the current build doesn't use from vcpkg's package cache.

GitHub keeps 10 GB of caches per repository. After a compiler update every package is built again,
and without this step the cache would hold the old and the new copy of each of them.

Usage: prune_package_cache.py CACHE_DIR INSTALLED_DIR
"""

import hashlib
import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    cache, installed = (pathlib.Path(argument) for argument in sys.argv[1:])

    # vcpkg names an archive after the SHA256 of the file that describes how it was built.
    used = {
        hashlib.sha256(path.read_bytes()).hexdigest()
        for path in installed.glob("*/share/*/vcpkg_abi_info.txt")
    }
    archives = {path.stem: path for path in cache.rglob("*.zip")}
    missing = len(used - archives.keys())
    # If vcpkg ever names its archives in another way, nothing matches and nothing is deleted.
    if not used or missing:
        print(f"Kept everything: {missing} of {len(used)} installed packages have no archive")
        return 0

    unused = [path for name, path in archives.items() if name not in used]
    freed = sum(path.stat().st_size for path in unused)
    for path in unused:
        path.unlink()
    print(f"Deleted {len(unused)} unused packages ({freed / 1e6:.0f} MB), kept {len(used)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
