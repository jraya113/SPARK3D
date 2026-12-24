# Looks at the Android app on a running emulator and taps its buttons. Other scripts read this file in,
# after they set `shots`, the folder for the pictures.
# shellcheck shell=bash

shot() {
  adb exec-out screencap -p > "$shots/$1.png"
  echo "$1: $(stat -c %s "$shots/$1.png") bytes"
}

# The place of a button by its name, or nothing. Android reads the names to people who cannot see.
place_of() {
  adb shell uiautomator dump /sdcard/ui.xml > /dev/null 2>&1 || true
  adb exec-out cat /sdcard/ui.xml 2> /dev/null | python3 -I -c '
import re, sys
for node in re.findall(r"<node [^>]*>", sys.stdin.read()):
    if f"=\"{sys.argv[1]}\"" in node:
        a, b, c, d = map(int, re.search(r"bounds=\"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", node).groups())
        print((a + c) // 2, (b + d) // 2)
        break
' "$1"
}

# Taps a button once it shows.
tap() {
  wait_for "$1"
  # shellcheck disable=SC2086 # Two numbers
  adb shell input tap $place
  sleep "${2:-3}"
}

# Waits for a button and keeps its place.
wait_for() {
  place=""
  for _ in $(seq 15); do
    place="$(place_of "$1")"
    [ -z "$place" ] || break
    sleep 3
  done
  if [ -z "$place" ]; then
    shot "no-$(tr -c 'a-zA-Z\n' '-' <<< "$1")"
    echo "::error::The interface has no button \"$1\""
    exit 1
  fi
}
