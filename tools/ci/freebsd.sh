#!/bin/sh
# Run in a disposable FreeBSD/amd64 guest, with the two submodules checked out.
set -eu
test "$(uname -s)" = FreeBSD && test "$(uname -m)" = amd64 || exit 2
case "${1:-}" in
    prepare)
        export ASSUME_ALWAYS_YES=yes
        pkg install -y ca_root_nss git cmake-core ninja python312 py312-msgpack curl nasm \
            pkgconf sqlite3 libiconv freetype2 fontconfig harfbuzz libX11 libXext libXcursor libXrandr \
            libXi libXfixes libXScrnSaver libXrender libXtst xorgproto wayland wayland-protocols \
            libxkbcommon mesa-dri mesa-libs vulkan-loader vulkan-headers xorg-vfbserver \
            xdpyinfo dejavu noto-sans-jp noto-sans-sc lcms2 tiff webp libavif
        exit 0
        ;;
    test) ;;
    *) echo "Usage: $0 prepare|test" >&2; exit 2 ;;
esac
work=$(mktemp -d /tmp/star-freebsd.XXXXXXXX)
export CC=cc CXX=c++ XDG_RUNTIME_DIR="$work/runtime"
mkdir -m 700 "$XDG_RUNTIME_DIR"
export DISPLAY=:91
Xvfb "$DISPLAY" -screen 0 1920x1080x24 -nolisten tcp >"$work/xserver.log" 2>&1 &
server=$!
trap 'kill "$server" 2>/dev/null || :; wait "$server" 2>/dev/null || :; rm -rf "$work"' EXIT
i=0
until xdpyinfo >/dev/null 2>&1; do
    i=$((i+1))
    if [ "$i" -ge 15 ]; then cat "$work/xserver.log" >&2; exit 1; fi
    sleep 1
done
mkdir -p build/bsd-sources build/ci-desktop/artifacts "$work/sources"
for f in build/bsd-sources/*.tar.gz; do
    if [ -f "$f" ]; then cp "$f" "$work/sources/"; fi
done
export STAR_TEST_VULKAN=1 GITHUB_ACTIONS=true
python3.12 tools/ci/build.py desktop --jobs 4 --shaders build/shaders --directory "$work" --package
cp "$work"/sources/*.tar.gz build/bsd-sources/
cp "$work"/artifacts/STAR-*-freebsd-x64.zip build/ci-desktop/artifacts/
