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

rm -rf /tmp/spark3d-smoke-test
# XcodeGen and Xcode disagree on relative paths unless the project lies beside its sources.
mkdir -p "$root/build/smoke-test"
cp "$root"/ios/smoke-test/* "$root/build/smoke-test/"
xcodegen --quiet --spec "$root/build/smoke-test/project.yml"
options=(-project "$root/build/smoke-test/SmokeTest.xcodeproj" -scheme SmokeTest
  -destination "id=$device" -derivedDataPath "$root/build/smoke-test/derived")
xcodebuild build-for-testing -quiet "${options[@]}"

xcrun simctl boot "$device"
xcrun simctl bootstatus "$device" -b
xcrun simctl install "$device" "$app"

# Qt writes its messages to the system log unless told that someone reads stderr.
export SIMCTL_CHILD_QT_ASSUME_STDERR_HAS_CONSOLE=1
# launch prints "<bundle>: <process id>"
pid="$(xcrun simctl launch --stdout="$PWD/$out/stdout.log" --stderr="$PWD/$out/stderr.log" \
  "$device" "$bundle" | awk '{print $NF}')"
sleep 60
xcrun simctl io "$device" screenshot "$out/0-started.png"
sleep 30
xcrun simctl io "$device" screenshot "$out/0-later.png"

status=0
ps -p "$pid" > /dev/null || { echo "SPARK3D stopped by itself"; status=1; }
cat "$out/stdout.log" || true
head -n 250 "$out/stderr.log" || true

run_test() {
  xcodebuild test-without-building "${options[@]}" > "$out/smoke-test.log" 2>&1 && return
  tail -n 80 "$out/smoke-test.log"
  return 1
}
xcrun simctl spawn "$device" log stream --level debug --style compact \
  --predicate 'process == "SPARK3D" OR process BEGINSWITH "SmokeTest"' > "$out/trace.log" 2>&1 &
trace=$!
if ! run_test; then
  # On a slow computer the test's own app can fail to start in time. Try again only when no test
  # began. A test that began and failed says something about SPARK3D.
  if grep -q "^Test Case .* started" "$out/smoke-test.log"; then
    status=1
  else
    echo "The test did not begin. Trying once more."
    run_test || status=1
  fi
fi
kill "$trace" || true
echo "== trace $(wc -l < "$out/trace.log")"
awk '/PINCH1/ { on = 1 } /PINCH4/ { print; on = 0 } on' "$out/trace.log" |
  grep -E "PINCH|qt\\.|[Tt]ouch|Handler" | cut -c1-420 | head -n 900
echo "== end of trace"
cp /tmp/spark3d-smoke-test/*.png "$out/" || status=1

if [ "$status" -ne 0 ]; then
  sleep 10
  cp "$HOME"/Library/Logs/DiagnosticReports/SPARK3D* "$out/" 2>/dev/null || true
fi
xcrun simctl shutdown "$device"
xcrun simctl delete "$device"
exit "$status"
