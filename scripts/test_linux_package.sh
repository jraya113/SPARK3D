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
if [ -e /opt/spark-vault ]; then # The package of Spark Vault, the program of its own
    desktop-file-validate /usr/share/applications/spark-vault.desktop
    xvfb-run -a timeout 120 spark-vault --self-test
    [ -x /opt/spark-vault/bin/spark3d-pdm-server ]
    echo "[OK] Spark Vault starts"
    apt-get remove -y -qq spark-vault > /dev/null
    [ ! -e /opt/spark-vault ] && [ ! -e /usr/bin/spark-vault ]
    echo "[OK] removed"
    exit 0
fi
desktop-file-validate /usr/share/applications/spark3d.desktop
has_type() {
    echo test > "/tmp/$1"
    gio info -a standard::content-type "/tmp/$1" | grep -q "content-type: application/$2\$"
}
for ending in SPARK spark spark3d; do has_type "part.$ending" x-spark3d; done
has_type assembly.SPARKS x-spark3d-assembly
for ending in SPARKD spark3ddraw; do has_type "sheet.$ending" x-spark3d-drawing; done
for ending in SPARKP spark3dshow; do has_type "show.$ending" x-spark3d-presentation; done
gio mime application/x-spark3d | grep -q '^Default application.*spark3d.desktop$'
gio mime application/x-spark3d-assembly | grep -q '^Default application.*spark3d.desktop$'
gio mime application/x-spark3d-presentation | grep -q '^Default application.*spark3d.desktop$'
gio mime application/x-spark3d-drawing | grep -q '^Default application.*spark3d.desktop$'
echo "[OK] a double-click on a .SPARK file starts SPARK3D"

# Without these modules the app starts, but its tablet interface stays empty.
controls=$(find /opt/spark3d -path '*/QtQuick/Controls/Basic/qmldir')
[ -n "$controls" ] || { echo "[ERROR] the package has no QML modules"; exit 1; }
xvfb-run -a timeout 120 spark3d --self-test /opt/spark3d/designs/openframe-5f/Top.step 2>&1 | tee /tmp/self-test.txt
if grep -q "is not installed" /tmp/self-test.txt; then
    echo "[ERROR] a QML module is missing"
    exit 1
fi
echo "[OK] the installed app starts and opens a file"

/opt/spark3d/bin/spark3d-bim example /tmp/office.ifc
/opt/spark3d/bin/spark3d-bim info /tmp/office.ifc | grep "^Parts: [1-9]" > /dev/null
echo "[OK] the program for buildings starts from the package"

# Only for the test: Python runs the check.
apt-get install -y -qq --no-install-recommends python3 > /dev/null
python3 "$(dirname "$0")/check_solver.py"
echo "[OK] CalculiX came along and works"

apt-get remove -y -qq spark3d > /dev/null
[ ! -e /opt/spark3d ] && [ ! -e /usr/bin/spark3d ]
echo "[OK] removed"
