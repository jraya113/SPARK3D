#!/usr/bin/env bash
# Adds a box in the installed Android app on a running tablet emulator, and fails when it does not show.
# Writes pictures to the given folder. The app has to be running.
set -euo pipefail

shots="${1:?Give a folder for the pictures}"
mkdir -p "$shots"
# shellcheck source=scripts/android_screen.sh
. "$(dirname "$0")/android_screen.sh"

shot empty
colors empty
tap "Add" 6
shot add-menu
tap "Box" 6
shot box-panel
# The panel asks for the size. Its preview goes with it, so only the new body stays.
tap "OK" 6
tap "Fit" 8
shot box
colors box
# An empty part shows its grid in the middle. The box covers it.
part="$(changed empty box)"
rm -f "$shots/empty.raw" "$shots/box.raw"
echo "The middle changed by $part %"
if [ "$part" -lt 90 ]; then
  echo "::error::The 3D view does not show the box"
  exit 1
fi
# The middle of the picture, where the box is.
read -r width height < <(python3 -I -c '
import struct, sys
print(*struct.unpack(">II", open(sys.argv[1], "rb").read(24)[16:]))' "$shots/box.png")
adb shell input tap $((width / 2)) $((height / 2))
sleep 8
shot face
