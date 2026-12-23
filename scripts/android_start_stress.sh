#!/usr/bin/env bash
# TEMPORARY, for the branch claude/android-start-diagnosis only.
# Starts the installed Android app many times on a running emulator and counts the starts whose
# window stays empty. For such a start it prints what the app wrote, and tries whether a change of
# the screen size brings the window back.
#
#   android_start_stress.sh FOLDER PLAN
#
# PLAN is a list of "mode:count" words. Modes:
#   plain   a normal start
#   starve  a start whose main thread has the lowest priority, beside two busy threads, while the
#           window shows
#   hogs    a start with twelve busy threads beside the main thread while the window shows
#   freeze  a start whose main thread is stopped for 25 ms again and again while the window shows,
#           so that Android's own thread is ahead of it
#   guarded       as freeze, with the surface guard of the fix switched on
#   plainguarded  a normal start with the surface guard switched on
set -uo pipefail

shots="${1:?Give a folder for the pictures}"
plan="${2:?Give a plan, such as plain:20 starve:20}"
app=org.spark3d.app
activity=$app/org.qtproject.qt.android.bindings.QtActivity
tools="${ANDROID_NDK_ROOT:-}/toolchains/llvm/prebuilt/linux-x86_64/bin"
mkdir -p "$shots"
declare -A tried hung
detailed=0

# Names the functions of the stack lines, from the files that the build made.
names() {
  python3 -I -c '
import os, re, subprocess, sys
tool, roots = sys.argv[1], sys.argv[2:]
found = {}
for root in roots:
    for folder, _, files in os.walk(root):
        for file in files:
            if file.endswith(".so"):
                path = os.path.join(folder, file)
                if file not in found or os.path.getsize(path) > os.path.getsize(found[file]):
                    found[file] = path
for line in sys.stdin:
    line = line.rstrip("\n")
    match = re.search(r"#\d+ (\S+\.so) \+0x([0-9a-f]+)", line)
    if match and match.group(1) in found and os.path.exists(tool):
        out = subprocess.run([tool, "-f", "-C", "-e", found[match.group(1)], "0x" + match.group(2)],
                             capture_output=True, text=True).stdout.split("\n")
        line += "  => " + out[0][:150]
    print(line)
' "$tools/llvm-addr2line" "${BUILD_DIR:-build}" "${QT_ANDROID_DIR:-/nonexistent}/lib" "${QT_ANDROID_DIR:-/nonexistent}/plugins"
}

picture_size() {
  adb exec-out screencap -p > "$shots/now.png"
  stat -c %s "$shots/now.png"
}

n=0
for word in $plan; do
  mode="${word%%:*}"
  count="${word##*:}"
  tried[$mode]=${tried[$mode]:-0}
  hung[$mode]=${hung[$mode]:-0}
  for _ in $(seq "$count"); do
    n=$((n + 1))
    adb shell am force-stop $app
    starve=0; nice=0; freeze=0; guard=0; limit=75
    case "$mode" in
      starve) starve=2; nice=19; limit=110 ;;
      hogs) starve=12; limit=100 ;;
      freeze) freeze=1; limit=130 ;;
      guarded) freeze=1; guard=1; limit=130 ;;
      plainguarded) guard=1 ;;
    esac
    adb shell "setprop debug.spark3d.starve $starve; setprop debug.spark3d.nice $nice; setprop debug.spark3d.freeze $freeze; setprop debug.spark3d.guard $guard"
    # Every fifth start is the first one of a newly installed app.
    if [ $((n % 5)) = 0 ]; then
      adb uninstall $app > /dev/null
      adb install -g apk/*.apk > /dev/null
    fi
    sleep 2
    adb logcat -c || true
    adb shell am start -W -n $activity > /dev/null
    began=$SECONDS
    size=0
    waits=""
    while [ $((SECONDS - began)) -lt $limit ]; do
      sleep 2
      size=$(picture_size)
      [ "$size" -lt 100000 ] || break
      # Qt waits for a surface and has not got one for 30 s: that start will not finish.
      window="$(adb logcat -d -s qt.qpa.window:D 2> /dev/null || true)"
      if grep -q 'waiting for Surface' <<< "$window" && ! grep -q 'valid Surface received true' <<< "$window"; then
        [ -n "$waits" ] || waits=$SECONDS
        [ $((SECONDS - waits)) -lt 30 ] || break
      fi
    done
    pid="$(adb shell pidof $app | tr -d '\r')"
    adb logcat -d --pid="$pid" > "$shots/log.txt" 2> /dev/null || true
    asked=$(grep -c 'waiting for Surface' "$shots/log.txt" || true)
    got=$(grep -c 'valid Surface received true' "$shots/log.txt" || true)
    tried[$mode]=$((${tried[$mode]} + 1))
    again=$(grep -c 'asked for it again' "$shots/log.txt" || true)
    echo "START $n $mode: $size bytes after $((SECONDS - began)) s, pid $pid, asked for a surface $asked times, got one $got times, the guard asked again $again times"
    if [ "${tried[$mode]}" -le 2 ] || [ "$size" -lt 100000 ]; then
      grep -E 'SPARK3D-DIAG: (step|starving|freezing)|Surface|asked for it again' "$shots/log.txt" | cut -c1-220 | head -n 40 | sed "s/^/STEPS $n /"
    fi
    [ "$size" -lt 100000 ] || continue

    hung[$mode]=$((${hung[$mode]} + 1))
    detailed=$((detailed + 1))
    [ "$detailed" -le 6 ] || continue
    cp "$shots/now.png" "$shots/hang-$n.png"
    # The app writes its threads to the log by itself, 30 s after its event loop stopped.
    for _ in $(seq 40); do
      adb logcat -d --pid="$pid" 2> /dev/null | sed -n '/waiting for Surface/,$p' | grep -q 'DUMP END' && break
      sleep 2
    done
    echo "::group::HANG $n: what the app wrote"
    adb logcat -d --pid="$pid" | grep -vE 'nativeloader|ziparchive|CompatibilityChange|GraphicsEnvironment' |
      cut -c1-330 | tail -n 400 | names | sed "s/^/LOG $n /"
    echo "::endgroup::"
    echo "::group::HANG $n: Android's views, surfaces and threads"
    adb shell dumpsys activity top | sed -n '/View Hierarchy/,/Looper/p' | cut -c1-200 | head -n 40 | sed "s/^/VIEWS $n /"
    adb shell dumpsys SurfaceFlinger --list | grep -i -E 'spark3d|SurfaceView' | sed "s/^/LAYER $n /"
    adb shell dumpsys window | grep -E 'mCurrentFocus|mFocusedApp' | sed "s/^/FOCUS $n /"
    adb logcat -b events -d | grep -E 'wm_on_|am_(crash|anr|kill|proc_died)|relaunch' | grep -E "QtActivity|$app" |
      cut -c1-200 | tail -n 20 | sed "s/^/EVENT $n /"
    adb shell top -H -b -n 1 -p "$pid" | head -n 40 | sed "s/^/TOP $n /"
    echo "::endgroup::"
    # A new size makes Android report the surface once more.
    adb shell wm size 2000x1400
    rescued=no
    began=$SECONDS
    while [ $((SECONDS - began)) -lt 60 ]; do
      sleep 2
      [ "$(picture_size)" -lt 100000 ] || { rescued="yes, after $((SECONDS - began)) s"; break; }
    done
    echo "RESCUE $n: a new screen size brought the window back: $rescued"
    adb logcat -d --pid="$pid" | grep -E 'SPARK3D-DIAG: step|Surface' | cut -c1-220 | tail -n 12 | sed "s/^/AFTER $n /"
    adb shell wm size reset
    sleep 3
  done
done

for mode in "${!tried[@]}"; do
  echo "RESULT $mode: ${tried[$mode]} starts, ${hung[$mode]} with an empty window"
done
rm -f "$shots/now.png" "$shots/log.txt"
