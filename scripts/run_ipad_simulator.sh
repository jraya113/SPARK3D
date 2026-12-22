#!/usr/bin/env bash
# Installs SPARK3D.app on a simulated iPad, starts it, then runs ios/smoke-test on it. Saves
# screenshots and the app's log. Fails when the app stops by itself. Needs jq and xcodegen.
# Usage: scripts/run_ipad_simulator.sh <SPARK3D.app> <output folder>
set -euo pipefail

app="$1"
out="$2"
bundle="org.spark3d.app"
mkdir -p "$out"
root="$(cd "$(dirname "$0")/.." && pwd)"

# The oldest system there is, and on it the oldest iPad that still gets it.
runtime="$(xcrun simctl list runtimes --json |
  jq -r '[.runtimes[] | select(.isAvailable and .platform == "iOS")]
    | sort_by(.version | split(".") | map(tonumber)) | .[0].identifier')"
types=com.apple.CoreSimulator.SimDeviceType
# A failed "simctl create" still prints a device id, so ask the system what it supports first.
model="$types.iPad--6th-generation-"
xcrun simctl list runtimes --json | jq -e --arg runtime "$runtime" --arg model "$model" \
  '.runtimes[] | select(.identifier == $runtime) | .supportedDeviceTypes
    | any(.identifier == $model)' > /dev/null || model="$types.iPad-10th-generation"
device="$(xcrun simctl create spark3d "$model" "$runtime")"
echo "Simulated iPad: $(xcrun simctl list devices | grep "$device") on $runtime"

xcrun simctl boot "$device"
xcrun simctl bootstatus "$device" -b
xcrun simctl install "$device" "$app"

# Qt writes its messages to the system log unless told that someone reads stderr.
export SIMCTL_CHILD_QT_ASSUME_STDERR_HAS_CONSOLE=1
export SIMCTL_CHILD_QSG_INFO=1 # TEMPORARY, with the next line
export SIMCTL_CHILD_QT_LOGGING_RULES="qt.rhi.*=true;qt.scenegraph.general=true;qt.widgets.painting=true;qt.qpa.backingstore*=true;qt.qpa.window=true;qt.qpa.glcontext=true"
# launch prints "<bundle>: <process id>"
pid="$(xcrun simctl launch --stdout="$PWD/$out/stdout.log" --stderr="$PWD/$out/stderr.log" \
  "$device" "$bundle" | awk '{print $NF}')"
sleep 30
sample "$pid" 5 -file "$out/sample-1.txt" > /dev/null 2>&1 || true # TEMPORARY
sleep 60
xcrun simctl io "$device" screenshot "$out/0-started.png"
sample "$pid" 5 -file "$out/sample-2.txt" > /dev/null 2>&1 || true # TEMPORARY
sleep 60
xcrun simctl io "$device" screenshot "$out/0-later.png"

status=0
ps -p "$pid" > /dev/null || { echo "SPARK3D stopped by itself"; status=1; }
cat "$out/stdout.log" || true
head -n 250 "$out/stderr.log" || true
for f in "$out"/sample-*.txt; do echo "== $f"; grep -v "^$" "$f" | cut -c1-230 | head -n 170; done # TEMPORARY

rm -rf /tmp/spark3d-smoke-test
xcodegen --quiet --spec "$root/ios/smoke-test/project.yml" --project "$root/build" \
  --project-root "$root/ios/smoke-test"
xcodebuild test -quiet -project "$root/build/SmokeTest.xcodeproj" -scheme SmokeTest \
  -destination "id=$device" -derivedDataPath "$root/build/smoke-test" || status=1
cp /tmp/spark3d-smoke-test/*.png "$out/" || status=1

if [ "$status" -ne 0 ]; then
  sleep 10
  cp "$HOME"/Library/Logs/DiagnosticReports/SPARK3D* "$out/" 2>/dev/null || true
fi
xcrun simctl shutdown "$device"
xcrun simctl delete "$device"
exit "$status"
