#!/usr/bin/env bash
# Installs a package in a clean Linux, starts the app and removes it again:
#   docker run --rm -v "$PWD:/work:ro" ubuntu:24.04 /work/scripts/test_linux_package.sh /work/Spark-Designer.deb
#   docker run --rm -v "$PWD:/work:ro" fedora:44 /work/scripts/test_linux_package.sh /work/Spark-Designer.rpm
#   docker run --rm -v "$PWD:/work:ro" archlinux /work/scripts/test_linux_package.sh /work/Spark-Designer.pkg.tar.zst
# An .AppImage is only started, on any of these systems. A second package of a newer version is installed
# over the first one. Run it only in a container: it installs packages for the whole system.
set -euo pipefail

package="$1"
update="${2:-}"
here="$(cd "$(dirname "$0")" && pwd)"
export LC_ALL=C.UTF-8

# ---- What is different in each system ----

prepare() { :; }
# Xvfb chooses a free number and writes it into the file.
screen_program=(sh -c 'exec Xvfb -displayfd 3 -screen 0 1600x1000x24 3> /tmp/display.txt')
if command -v apt-get > /dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    prepare() { apt-get update -qq; }
    add() { apt-get install -y -qq --no-install-recommends "$@" > /dev/null; }
    add_file() { add "$@"; }
    remove() { apt-get remove -y -qq "$1" > /dev/null; }
    tools=(xvfb desktop-file-utils shared-mime-info libglib2.0-bin python3)
    screen=(libcairo2 libsm6 libgl1 libegl1 libopengl0 libgomp1 libx11-xcb1)
elif command -v dnf > /dev/null; then
    add() { dnf install -y -q --setopt=install_weak_deps=False "$@" > /dev/null; }
    add_file() { dnf install -y -q --setopt=install_weak_deps=False --nogpgcheck "$@" > /dev/null; }
    remove() { dnf remove -y -q "$1" > /dev/null; }
    tools=(xorg-x11-server-Xvfb desktop-file-utils shared-mime-info glib2 python3)
    screen=(libSM libglvnd-glx libglvnd-egl libglvnd-opengl libgomp libX11-xcb)
    if grep -q "^PLATFORM_ID=.*el10" /etc/os-release; then
        # Red Hat 10 and its relatives have no Xvfb, and a part of what takes its place only in this extra collection.
        prepare() { dnf install -y -q epel-release > /dev/null && dnf config-manager --set-enabled crb; }
        tools=(xwayland-run weston mesa-dri-drivers desktop-file-utils shared-mime-info glib2 python3)
        screen_program=(xwfb-run -c weston -- sh -c 'cp "$XAUTHORITY" /tmp/screen-key; echo "${DISPLAY#:}" > /tmp/display.txt; exec sleep infinity')
    fi
elif command -v zypper > /dev/null; then
    add() { zypper -q --non-interactive install --no-recommends "$@" > /dev/null; }
    add_file() { zypper -q --non-interactive install --no-recommends --allow-unsigned-rpm "$@" > /dev/null; }
    remove() { zypper -q --non-interactive remove "$1" > /dev/null; }
    tools=(xorg-x11-server-Xvfb desktop-file-utils shared-mime-info glib2-tools python3)
    screen=(libcairo2 libSM6 Mesa-libGL1 Mesa-libEGL1 libglvnd libgomp1 libX11-xcb1)
elif command -v pacman > /dev/null; then
    prepare() { pacman -Syu --noconfirm > /dev/null 2>&1; }
    add() { pacman -S --noconfirm --needed "$@" > /dev/null 2>&1; }
    add_file() { pacman -U --noconfirm "$@" > /tmp/pacman.txt 2>&1 || { cat /tmp/pacman.txt; return 1; }; }
    remove() { pacman -R --noconfirm "$1" > /dev/null; }
    tools=(xorg-server-xvfb desktop-file-utils shared-mime-info glib2 python)
    screen=(libsm libglvnd mesa libgomp)
else
    echo "[ERROR] this system has no installer that the test knows"
    exit 1
fi

fail() {
    echo "[ERROR] $1"
    exit 1
}

start_screen() {
    "${screen_program[@]}" > /dev/null 2>&1 &
    for _ in $(seq 200); do
        if [ -s /tmp/display.txt ]; then
            DISPLAY=":$(cat /tmp/display.txt)"
            export DISPLAY XAUTHORITY=/tmp/screen-key # Only xwfb-run makes a key.
            return
        fi
        sleep 0.1
    done
    fail "the screen for the test did not start"
}

self_test() {
    # Without some modules the app starts, but its tablet interface stays empty.
    timeout 300 "$@" 2>&1 | tee /tmp/self-test.txt
    ! grep -q "is not installed" /tmp/self-test.txt || fail "a QML module is missing"
}

# KiCad is an AppImage, and most containers can't open one as a folder, so it unpacks itself for this.
kicad_test() {
    kicad=$(find "$1" -path '*/toolchains/kicad/*.AppImage')
    [ -n "$kicad" ] || fail "KiCad is missing"
    (
        cd /tmp
        [ -e /dev/fuse ] || export APPIMAGE_EXTRACT_AND_RUN=1
        "$kicad" kicad-cli version | tee /tmp/kicad.txt
    )
    grep -q '^10\.' /tmp/kicad.txt || fail "KiCad does not start"
    echo "[OK] KiCad came along and starts"
}

# ---- An AppImage: nothing to install or remove ----

. /etc/os-release
echo "$PRETTY_NAME, $(basename "$package")"
prepare
if [[ "$package" == *.AppImage ]]; then
    # A desktop has the second ones. The libraries that the AppImage brings along are not among them.
    add "${tools[@]}" "${screen[@]}"
    # Containers can't open files as folders unless they are told to, so the AppImage unpacks itself.
    [ -e /dev/fuse ] || export APPIMAGE_EXTRACT_AND_RUN=1
    start_screen
    if [[ "$(basename "$package")" == Spark-Vault* ]]; then
        self_test "$package" --self-test
        echo "[OK] Spark Vault starts"
        exit 0
    fi
    cd /tmp
    "$package" --appimage-extract > /dev/null
    self_test "$package" --self-test /tmp/squashfs-root/designs/openframe-5f/Top.step
    echo "[OK] the app starts and opens a file"
    python3 "$here/check_solver.py" squashfs-root
    echo "[OK] CalculiX came along and works"
    kicad_test /tmp/squashfs-root
    exit 0
fi

# ---- A package ----

add_file "$package"
echo "[OK] installed, with the packages that it asks for"
if [ -n "$update" ]; then
    add_file "$update"
    echo "[OK] updated"
fi
app=spark-designer
[ ! -e /opt/spark-vault ] || app=spark-vault
command -v find > /dev/null || add findutils
missing=$(find "/opt/$app" -type f \( -name '*.so*' -o -perm -100 \) -exec ldd {} \; 2>&1 | grep "not found" | sort -u || true)
[ -z "$missing" ] || fail "the package does not ask for: $missing"
echo "[OK] every library is there"

# Only for the test: a screen, and the tools that Linux desktops have for menus and file types.
add "${tools[@]}"
start_screen
desktop-file-validate "/usr/share/applications/$app.desktop"
if [ "$app" = spark-vault ]; then
    self_test spark-vault --self-test
    [ -x /opt/spark-vault/bin/spark3d-pdm-server ]
    echo "[OK] Spark Vault starts"
else
    # Installers of other systems do these two by themselves, but not in every container.
    update-mime-database /usr/share/mime
    update-desktop-database -q
    has_type() {
        echo test > "/tmp/$1"
        gio info -a standard::content-type "/tmp/$1" > /tmp/type.txt
        grep -q "content-type: application/$2\$" /tmp/type.txt || fail "$1 is not $2"
    }
    for ending in SPARK spark spark3d; do has_type "part.$ending" x-spark3d; done
    has_type assembly.SPARKS x-spark3d-assembly
    for ending in SPARKD spark3ddraw; do has_type "sheet.$ending" x-spark3d-drawing; done
    for ending in SPARKP spark3dshow; do has_type "show.$ending" x-spark3d-presentation; done
    for type in "" -assembly -presentation -drawing; do
        gio mime "application/x-spark3d$type" > /tmp/program.txt
        grep -q '^Default application.*spark-designer.desktop$' /tmp/program.txt || fail "no program for x-spark3d$type"
    done
    echo "[OK] a double-click on a .SPARK file starts Spark Designer"

    [ -n "$(find /opt/spark-designer -path '*/QtQuick/Controls/Basic/qmldir')" ] || fail "the package has no QML modules"
    self_test spark-designer --self-test /opt/spark-designer/designs/openframe-5f/Top.step
    echo "[OK] the installed app starts and opens a file"

    /opt/spark-designer/bin/spark3d-bim example /tmp/office.ifc
    /opt/spark-designer/bin/spark3d-bim info /tmp/office.ifc | grep "^Parts: [1-9]" > /dev/null
    echo "[OK] the program for buildings starts from the package"

    python3 "$here/check_solver.py" /opt/spark-designer
    echo "[OK] CalculiX came along and works"
    kicad_test /opt/spark-designer
fi

remove "$app"
[ ! -e "/opt/$app" ] && [ ! -e "/usr/bin/$app" ] && [ ! -e "/usr/share/applications/$app.desktop" ] || fail "files stay behind"
echo "[OK] removed"
