#!/usr/bin/env bash
# Wallpaper Engine Studio installer: dependencies, build, install.
set -euo pipefail

APP=wallpaper-engine-studio
SRC=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
PREFIX="$HOME/.local"
BUILD_TYPE=Release
DEPS=1
AUTOSTART=0
UNINSTALL=0

usage() {
    cat <<EOF
Usage: ./install.sh [options]
  --prefix DIR   install prefix (default: ~/.local)
  --no-deps      do not install system packages
  --debug        debug build
  --autostart    add an XDG autostart entry (starts hidden with --daemon)
  --uninstall    remove the installed files (settings and wallpapers are kept)
  -h, --help     show this help
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) [ $# -ge 2 ] || { echo "--prefix needs a directory" >&2; exit 1; }; PREFIX=$2; shift ;;
        --no-deps) DEPS=0 ;;
        --debug) BUILD_TYPE=Debug ;;
        --autostart) AUTOSTART=1 ;;
        --uninstall) UNINSTALL=1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 1 ;;
    esac
    shift
done

PREFIX=$(realpath -m "$PREFIX")
AUTOSTART_FILE="${XDG_CONFIG_HOME:-$HOME/.config}/autostart/$APP.desktop"

# Run with sudo only when the prefix is not writable by the current user
SUDO=""
probe=$PREFIX
while [ ! -e "$probe" ]; do probe=$(dirname "$probe"); done
[ -w "$probe" ] || SUDO=sudo

if [ "$UNINSTALL" = 1 ]; then
    $SUDO rm -f "$PREFIX/bin/$APP" "$PREFIX/share/applications/$APP.desktop"
    $SUDO rm -rf "$PREFIX/share/$APP" "$PREFIX/share/licenses/$APP"
    rm -f "$AUTOSTART_FILE"
    echo "Removed from $PREFIX."
    exit 0
fi

install_deps() {
    if command -v pacman >/dev/null; then
        sudo pacman -S --needed base-devel cmake zlib qt6-base qt6-declarative qt6-quick3d \
            qt6-multimedia qt6-webengine qt6-shadertools layer-shell-qt pipewire playerctl
    elif command -v dnf >/dev/null; then
        echo "Note: Fedora package list is untested."
        sudo dnf install gcc-c++ cmake make zlib-devel qt6-qtbase-devel qt6-qtbase-private-devel \
            qt6-qtdeclarative-devel qt6-qtquick3d-devel qt6-qtmultimedia-devel qt6-qtwebengine-devel \
            qt6-qtshadertools-devel layer-shell-qt-devel pipewire-utils playerctl
    elif command -v apt-get >/dev/null; then
        echo "Note: Debian/Ubuntu package list is untested."
        sudo apt-get install build-essential cmake zlib1g-dev qt6-base-dev qt6-base-private-dev \
            qt6-declarative-dev qt6-quick3d-dev qt6-multimedia-dev qt6-webengine-dev \
            qt6-shadertools-dev liblayershellqtinterface-dev pipewire-bin playerctl \
            qml6-module-qtquick-controls qml6-module-qtquick-layouts qml6-module-qtquick-window \
            qml6-module-qtquick-particles qml6-module-qtmultimedia qml6-module-qtwebengine
    else
        echo "Unknown distribution: install the dependencies listed in README.md, then use --no-deps." >&2
        exit 1
    fi
}

[ "$DEPS" = 1 ] && install_deps

BUILD_DIR="$SRC/build-install"
cmake -S "$SRC" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build "$BUILD_DIR" --target "$APP" -j"$(nproc)"
$SUDO cmake --install "$BUILD_DIR"

# Desktop launchers may not have <prefix>/bin in PATH: write the absolute path
$SUDO sed -i "s|^Exec=.*|Exec=\"$PREFIX/bin/$APP\"|" "$PREFIX/share/applications/$APP.desktop"

if [ "$AUTOSTART" = 1 ]; then
    mkdir -p "$(dirname "$AUTOSTART_FILE")"
    sed "s|^Exec=.*|Exec=\"$PREFIX/bin/$APP\" --daemon|" \
        "$PREFIX/share/applications/$APP.desktop" > "$AUTOSTART_FILE"
    echo "Autostart entry: $AUTOSTART_FILE"
    echo "Hyprland without uwsm ignores XDG autostart; add to your config instead:"
    echo "  exec-once = $PREFIX/bin/$APP --daemon"
fi

echo "Installed: $PREFIX/bin/$APP"
case ":$PATH:" in *":$PREFIX/bin:"*) ;; *) echo "Note: $PREFIX/bin is not in your PATH." ;; esac
command -v steamcmd >/dev/null || echo "Optional: install steamcmd to download from the Steam Workshop (AUR on Arch)."
