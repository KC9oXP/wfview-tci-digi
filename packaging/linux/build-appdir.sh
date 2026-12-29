#!/usr/bin/env bash
# Collects the built program, the FT8/FT4 library, Qt and the license files in AppDir
# and makes the AppImage from it. build-deb.sh makes the .deb from the same AppDir.
#
# Usage: build-appdir.sh <build-dir> <ftx-dir> <version> <x86_64|aarch64> <out-dir>
# Needs linuxdeploy-<arch>.AppImage and linuxdeploy-plugin-qt-<arch>.AppImage in the
# current folder, and QMAKE set to Qt 6's qmake.
set -euo pipefail
build="$1"; ftx="$2"; ver="$3"; arch="$4"; out="$5"
repo="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$out"
rm -rf AppDir
mkdir -p AppDir/usr/share/doc/wfview-tci-digi
cp "$repo"/README.md "$repo"/LICENSE "$repo"/THIRD-PARTY-NOTICES.txt \
   "$repo"/resources/sounds/LICENSE-Kokoro.txt AppDir/usr/share/doc/wfview-tci-digi/
export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1   # no FUSE on GitHub's machines
export LINUXDEPLOY_OUTPUT_VERSION="$ver"
image="wfview-tci-digi-$ver-$arch.AppImage"
export LDAI_OUTPUT="$image" OUTPUT="$image"
# The FT8/FT4 library goes in usr/lib with what it needs (libgfortran, libfftw3f).
"./linuxdeploy-$arch.AppImage" --appdir AppDir \
  --executable "$build/wfview-tci-digi" \
  --library "$ftx/libftx.so" --library "$ftx/libftx_tx.so" \
  --desktop-file "$repo/dist/linux/wfview-tci-digi.desktop" \
  --icon-file "$repo/icons/wfview-tci-digi.png" \
  --plugin qt --output appimage
mv "$image" "$out/"
# Nothing may be missing in the program, the X11 platform plugin or the FT8/FT4 library.
if LD_LIBRARY_PATH=AppDir/usr/lib ldd AppDir/usr/bin/wfview-tci-digi AppDir/usr/plugins/platforms/libqxcb.so \
     AppDir/usr/lib/libftx.so AppDir/usr/lib/libftx_tx.so | grep "not found"; then
  echo "missing libraries in AppDir"; exit 1
fi
ls -l "$out/$image"
