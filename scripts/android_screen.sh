# Looks at the Android app on a running emulator and taps its buttons. Other scripts read this file in,
# after they set `shots`, the folder for the pictures.
# shellcheck shell=bash

shot() {
  adb exec-out screencap -p > "$shots/$1.png"
  echo "$1: $(stat -c %s "$shots/$1.png") bytes"
}

# The colors of the screen as they are, for `changed`.
colors() { adb exec-out screencap > "$shots/$1.raw"; }

# How many percent of the middle of the screen changed between two `colors`.
changed() {
  python3 -I -c '
import struct, sys
a, b = (open(name, "rb").read() for name in sys.argv[1:])
width, height = struct.unpack("<II", a[:8])
start = len(a) - 4 * width * height
if start < 0 or len(a) != len(b) or a[:8] != b[:8]:
    sys.exit("The two pictures do not fit together")
other = total = 0
for y in range(height // 2 - 100, height // 2 + 100, 4):
    for x in range(width // 2 - 100, width // 2 + 100, 4):
        at = start + 4 * (y * width + x)
        other += max(abs(a[at + i] - b[at + i]) for i in range(3)) > 20
        total += 1
print(100 * other // total)' "$shots/$1.raw" "$shots/$2.raw"
}

# How many percent of the top quarter of the screen in a `colors` are gold, as in the logo.
gold_at_top() {
  python3 -I -c '
import struct, sys
a = open(sys.argv[1], "rb").read()
width, height = struct.unpack("<II", a[:8])
start = len(a) - 4 * width * height
if start < 0:
    sys.exit("The picture is too short")
gold = total = 0
for at in range(start, start + 4 * width * (height // 4), 12):
    red, green, blue = a[at:at + 3]
    gold += red > 200 and green > 130 and blue < 120
    total += 1
print(f"{100 * gold / total:.2f}")' "$shots/$1.raw"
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
