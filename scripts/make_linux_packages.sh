#!/usr/bin/env bash
# Makes every Linux download of a version, on Ubuntu 24.04:
#   scripts/make_linux_packages.sh v1.2.3 package/SparkDesigner package/SparkVault release
# The two folders in the middle are the ones that `cmake --install` filled (packaging/README.md).
# It needs the packages dpkg-dev, rpm, libarchive-tools, zstd, squashfs-tools and patchelf.
set -euo pipefail

[ $# = 4 ] || { sed -n '2,5s/^# //p' "$0"; exit 1; }
tag="$1"
designer="$(realpath "$2")"
vault="$(realpath "$3")"
mkdir -p "$4"
output="$(realpath "$4")"
here="$(cd "$(dirname "$0")" && pwd)"

"$here/setup_tools.sh" --tools appimage
for kind in deb rpm pkg.tar.zst AppImage; do
    python3 "$here/make_installer.py" linux "$designer" "$output/Spark-Designer-$tag-linux-x64.$kind" --tag "$tag"
    python3 "$here/make_installer.py" linux "$vault" "$output/Spark-Vault-$tag-linux-x64.$kind" --tag "$tag" --app spark-vault
done
# Its top folder is always called SparkDesigner.
tar -czf "$output/Spark-Designer-$tag-linux-x64.tar.gz" --owner=root:0 --group=root:0 \
    --transform "s,^\./,SparkDesigner/,;s,^\.\$,SparkDesigner," -C "$designer" .
python3 "$here/check_personal_info.py" package "$output"/*-linux-x64.*
