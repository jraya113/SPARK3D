#!/usr/bin/env bash
# Installs the .deb in a clean Ubuntu, starts the app and removes it again:
#   docker run --rm -v "$PWD:/work:ro" ubuntu:24.04 /work/scripts/test_linux_package.sh /work/SPARK3D.deb
# Run it only in a container: it installs packages for the whole system.
set -euo pipefail

deb="$1"
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends "$deb" > /dev/null
echo "[OK] installed, with the packages that it asks for"

# Only for the test: a screen, and the tools that Linux desktops have for menus and file types.
apt-get install -y -qq --no-install-recommends xvfb xauth desktop-file-utils shared-mime-info libglib2.0-bin > /dev/null
desktop-file-validate /usr/share/applications/spark3d.desktop
echo test > /tmp/part.spark3d
gio info -a standard::content-type /tmp/part.spark3d | grep -q 'content-type: application/x-spark3d$'
gio mime application/x-spark3d | grep -q '^Default application.*spark3d.desktop$'
gio mime application/x-spark3d-presentation | grep -q '^Default application.*spark3d.desktop$'
gio mime application/x-spark3d-drawing | grep -q '^Default application.*spark3d.desktop$'
echo "[OK] a double-click on a .spark3d file starts SPARK3D"

xvfb-run -a timeout 120 spark3d --self-test /opt/spark3d/designs/openframe-5f/Top.step
echo "[OK] the installed app starts and opens a file"

# Only for the test: Python runs the check.
apt-get install -y -qq --no-install-recommends python3 > /dev/null
python3 "$(dirname "$0")/check_solver.py"
echo "[OK] CalculiX came along and works"

apt-get remove -y -qq spark3d > /dev/null
[ ! -e /opt/spark3d ] && [ ! -e /usr/bin/spark3d ]
echo "[OK] removed"
