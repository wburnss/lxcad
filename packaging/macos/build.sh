#!/bin/bash
# Builds Rig Plan.app and Rig-Plan-<version>-<arch>.dmg on a Mac.
#
#   brew install libarchive pkg-config cmake
#   Qt 6.10 with Qt Quick 3D, from Qt's installer or aqtinstall (Homebrew's
#   Qt works too); QT_ROOT_DIR names it, else Homebrew's is used.
#   packaging/macos/build.sh            # the app and the disk image
#   packaging/macos/build.sh --test     # the tests first
#
# The app is signed ad hoc, not with a Developer ID: the first time, open it
# with a right click > Open (or allow it in System Settings > Privacy & Security).
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
build="$root/build-macos"
# The version set in CMakeLists.txt's project().
version="$(sed -n 's/^project(rigplan VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")"
arch="$(uname -m)"

brew_prefix() { brew --prefix "$1" 2>/dev/null || { echo "Missing: brew install $1" >&2; exit 1; }; }
qt="${QT_ROOT_DIR:-$(brew_prefix qt)}"
libarchive="$(brew_prefix libarchive)"

# Homebrew keeps libarchive out of the default paths.
export PKG_CONFIG_PATH="$libarchive/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

mkdir -p "$build"

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0
cmake --build "$build" -j"$(sysctl -n hw.ncpu)"

if [[ "${1:-}" == "--test" ]]; then
  QT_QPA_PLATFORM=offscreen ctest --test-dir "$build" --output-on-failure
fi

app="$build/Rig Plan.app"
# Qt, its QML modules (Quick 3D among them) and libarchive into the app.
"$qt/bin/macdeployqt" "$app" -qmldir="$root/src" -verbose=1
codesign --force --deep --sign - "$app"

# A disk image with the app and a link to Applications, to drag it there.
stage="$build/dmg"
rm -rf "$stage"
mkdir -p "$stage"
cp -R "$app" "$stage/"
ln -s /Applications "$stage/Applications"
dmg="$build/Rig-Plan-$version-$arch.dmg"
rm -f "$dmg"
hdiutil create -volname "Rig Plan" -srcfolder "$stage" -ov -format UDZO "$dmg"
echo "$dmg"
