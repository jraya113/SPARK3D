#!/usr/bin/env bash
# Installs SPARK3D.app on a simulated iPad, starts it and saves a screenshot and its log.
# Fails when the app is not running afterwards.
# Usage: scripts/run_ipad_simulator.sh <SPARK3D.app> <output folder>
set -euo pipefail

app="$1"
out="$2"
bundle="org.spark3d.app"
runtime="iOS-18-5"
mkdir -p "$out"

device="$(xcrun simctl list devices available --json |
  jq -r --arg rt "$runtime" '.devices | to_entries[] | select(.key | endswith($rt)) | .value[]
    | select(.name | startswith("iPad Pro 11-inch")) | .udid' | head -n 1)"
[ -n "$device" ] || { echo "No simulated iPad with $runtime"; exit 1; }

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
exit "$status"
