#!/usr/bin/env bash
# Shows the installed Android app on a running emulator as a phone, as a phone on its side and as a
# foldable that opens, and opens a file from another app. Writes pictures to the given folder.
# Fails when the app stops or its interface does not show.
set -euo pipefail

shots="${1:?Give a folder for the pictures}"
app=org.spark3d.app
mkdir -p "$shots"

# shellcheck source=scripts/android_screen.sh
. "$(dirname "$0")/android_screen.sh"

# Android's own home screen may stop when the screen changes, and its message would cover the app.
adb shell settings put global hide_error_dialogs 1
adb logcat -c
adb shell am force-stop $app
adb shell wm size 1080x2400
adb shell wm density 420
sleep 5
adb shell am start -W -n $app/org.qtproject.qt.android.bindings.QtActivity
wait_for "Try an example"
sleep 3
shot phone-start
colors phone-start
gold="$(gold_at_top phone-start)"
rm "$shots/phone-start.raw"
echo "Gold at the top of the start screen: $gold percent"
if ! python3 -I -c 'import sys; sys.exit(float(sys.argv[1]) < 0.5)' "$gold"; then
  echo "::error::The start screen does not show the logo"
  failed=1
fi
tap "Try an example"
wait_for "Explode"
sleep 5
shot phone
tap "Explode" 4
shot phone-explode
tap "Explode"
tap "Section" 4
shot phone-section
tap "Section"
# Every finish and light needs a shader that this phone accepts.
tap "Look" 3
tap "Anodized Aluminum" 4
shot phone-metal
tap "Warm" 4
shot phone-metal-warm
tap "Lab" 4
shot phone-metal-lab
tap "Plain" 3
tap "Look" 2

# The same app goes on while the screen changes.
adb shell wm size 2400x1080
sleep 8
shot phone-sideways
adb shell wm size 1840x2208
sleep 8
shot foldable
adb shell wm size 1080x2400
sleep 5

# A file that another app shows with SPARK3D
cat > "$shots/wedge.stl" <<'STL'
solid wedge
facet normal 0 0 -1
outer loop
vertex 0 0 0
vertex 0 30 0
vertex 40 0 0
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 0 0 0
vertex 40 0 0
vertex 0 0 20
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 0 0 0
vertex 0 0 20
vertex 0 30 0
endloop
endfacet
facet normal 0.4 0.5 0.8
outer loop
vertex 40 0 0
vertex 0 30 0
vertex 0 0 20
endloop
endfacet
endsolid wedge
STL
adb push "$shots/wedge.stl" /sdcard/Download/wedge.stl
adb shell content call --uri content://media --method scan_file --arg /sdcard/Download/wedge.stl || true
id="$(adb shell content query --uri content://media/external/file --projection _id --where "\"_display_name='wedge.stl'\"" |
  sed -n 's/.*_id=\([0-9]*\).*/\1/p' | tail -n 1)"
echo "The file has the number ${id:-none}"
if [ -n "$id" ]; then
  adb shell am start -W -a android.intent.action.VIEW -t application/octet-stream \
    -d "content://media/external/file/$id" --grant-read-uri-permission $app
  sleep 12
  shot phone-opened-file
  if [ -z "$(place_of wedge)" ]; then
    echo "::error::The app did not open the file of another app"
    adb exec-out cat /sdcard/ui.xml | grep -oE '(text|content-desc)="[^"]+"' || true # What it says instead
    failed=1
  fi
fi

adb logcat -d > "$shots/logcat-phone.txt"
grep -E 'FATAL|DEBUG  *:|F libc|qrc:/| default :' "$shots/logcat-phone.txt" | cut -c1-300 | tail -n 80 || true
# A shader that this phone refuses, for example, leaves the model drawn wrong.
if grep -E ' E VTK +:' "$shots/logcat-phone.txt" | cut -c1-300 | head -n 60 | grep .; then
  echo "::error::The 3D view reported a problem"
  failed=1
fi
adb shell pidof $app
if grep -qE 'qrc:/.*(unavailable|not found|not installed|Error)' "$shots/logcat-phone.txt"; then
  echo "::error::The phone interface reported a problem"
  failed=1
fi
adb shell wm size reset
adb shell wm density reset
exit "${failed:-0}"
