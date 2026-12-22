#!/usr/bin/env bash
# Installs SPARK3D.app on a simulated iPad, starts it and saves a screenshot and its log.
# Fails when the app is not running afterwards.
# Usage: scripts/run_ipad_simulator.sh <SPARK3D.app> <output folder>
set -euo pipefail

app="$1"
out="$2"
bundle="org.spark3d.app"
mkdir -p "$out"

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
xcrun simctl io "$device" screenshot "$out/ipad.png"

status=0
ps -p "$pid" > /dev/null || { echo "SPARK3D stopped by itself"; status=1; }
cat "$out/stdout.log" "$out/stderr.log" || true
if [ "$status" -ne 0 ]; then
  sleep 10
  cp "$HOME"/Library/Logs/DiagnosticReports/SPARK3D* "$out/" 2>/dev/null || true
fi
xcrun simctl shutdown "$device"
xcrun simctl delete "$device"
exit "$status"
