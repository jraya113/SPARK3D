#!/usr/bin/env bash
# Adds a box in the installed Android app on a running tablet emulator, and fails when it does not show.
# Writes pictures to the given folder. The app has to be running.
set -euo pipefail

shots="${1:?Give a folder for the pictures}"
mkdir -p "$shots"
# shellcheck source=scripts/android_screen.sh
. "$(dirname "$0")/android_screen.sh"

size_of() { stat -c %s "$shots/$1.png"; }

shot empty
tap "Add" 6
shot add-menu
tap "Box" 6
tap "Fit" 8
shot box
# A new part is empty, without a grid. A shaded box on its grid makes the picture more than twice as large.
if [ "$(size_of box)" -lt $(($(size_of empty) * 3 / 2)) ]; then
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
