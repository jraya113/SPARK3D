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
device="$(xcrun simctl create spark3d-old "$types.iPad--6th-generation-" "$runtime" 2> /dev/null ||
  xcrun simctl create spark3d "$types.iPad-10th-generation" "$runtime")"
echo "Simulated iPad: $(xcrun simctl list devices | grep "$device") on $runtime"

xcrun simctl boot "$device"
xcrun simctl bootstatus "$device" -b
xcrun simctl install "$device" "$app"

# launch prints "<bundle>: <process id>"
pid="$(xcrun simctl launch --stdout="$PWD/$out/stdout.log" --stderr="$PWD/$out/stderr.log" \
  "$device" "$bundle" | awk '{print $NF}')"
sleep 45
xcrun simctl io "$device" screenshot "$out/0-started.png"

status=0
ps -p "$pid" > /dev/null || { echo "SPARK3D stopped by itself"; status=1; }
cat "$out/stdout.log" "$out/stderr.log" || true

rm -rf /tmp/spark3d-smoke-test
xcodegen --quiet --spec "$root/ios/smoke-test/project.yml" --project "$root/build"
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
