#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
system=$(uname -s)

usage() {
    cat <<'HELP'
Usage: ./build.sh [native|pi|all]
  native   Build the Mac app or a local Debian package (default).
  pi       Build for Raspberry Pi OS, using Docker outside ARM Linux.
  all      Build both the Mac app and the Pi package on macOS.
HELP
}

check_tools() {
    for tool in make c++ sdl2-config libpng-config; do
        if ! command -v "$tool" >/dev/null; then
            echo "Missing $tool. See README.md for build dependencies." >&2
            exit 1
        fi
    done
}

build_native() {
    case "$system" in
        Darwin)
            PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
            export PATH
            check_tools
            make -j4 app
            echo "Open $PWD/build/Fireplace.app in Finder."
            ;;
        Linux)
            check_tools
            make -j4 package deb
            echo "Install $PWD/build/fireplace-$(dpkg --print-architecture).deb to add Fireplace to the applications menu."
            ;;
        *) echo "Native builds require macOS or Debian Linux." >&2; exit 1 ;;
    esac
}

build_pi() {
    case "$system-$(uname -m)" in
        Linux-aarch64|Linux-arm*) build_native; return ;;
    esac
    if ! command -v docker >/dev/null || ! docker info >/dev/null 2>&1; then
        echo "Start Docker to build the Pi package here, or run ./build.sh on the Pi." >&2
        exit 1
    fi
    # Stream just the sources so Docker needs no host directory mounts and
    # can't accidentally reuse macOS object files.
    mkdir -p build
    docker build --platform linux/arm64 -t fireplace-pi-builder:bookworm - < linux/Dockerfile
    COPYFILE_DISABLE=1 tar --format=ustar -cf - src assets docs/artwork.md docs/features.md docs/development.md docs/preview.png \
        docs/remote.png docs/remote-mobile.png docs/screen.png docs/messages.png docs/crackle.m4a \
        macos/icon.png linux Makefile VERSION README.md LICENSE |
        docker run --rm -i --platform linux/arm64 --user 1000:1000 \
            fireplace-pi-builder:bookworm sh -ec '
            cd "$(mktemp -d)"
            tar -xf -
            make -j4 package deb >&2
            desktop-file-validate linux/fireplace.desktop >&2
            tar -C build -cf - fireplace-arm64.deb fireplace-linux-aarch64.tar.gz
        ' | tar -C build -xf -
    echo "Copy $PWD/build/fireplace-arm64.deb to the Pi and open it to install Fireplace."
}

if [ "$#" -gt 1 ]; then usage >&2; exit 2; fi
case "${1:-native}" in
    native) build_native ;;
    pi) build_pi ;;
    all)
        if [ "$system" = Darwin ]; then build_native; fi
        build_pi
        ;;
    -h|--help) usage ;;
    *) usage >&2; exit 2 ;;
esac
