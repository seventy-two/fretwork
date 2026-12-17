#!/bin/sh
# release.sh VERSION WINDOWS_EXE: makes the downloads for a release in
# dist/: the Windows installer and a zip of the exe (built on Windows by
# build.bat, from a folder whose path says nothing about whoever built
# it: imgui's asserts carry their file's full path), and a Linux tarball
# of this machine's build with its SDL3 alongside, found through $ORIGIN.
# Needs makensis (apt install nsis) and zip.
set -e
VERSION=$1
EXE=$2
[ -n "$VERSION" ] && [ -f "$EXE" ] || { echo "usage: tools/release.sh VERSION path/to/shredline.exe" >&2; exit 2; }
cd "$(dirname "$0")/.."
rm -rf dist && mkdir -p dist

# Windows.
cp "$EXE" dist/shredline.exe
makensis -V2 -DVERSION="$VERSION" -DEXE="$(pwd)/dist/shredline.exe" -DOUT="$(pwd)/dist/shredline-$VERSION-setup.exe" installer/shredline.nsi
cp res/bravura-OFL.txt res/chakrapetch-OFL.txt dist/
cp res/ww2ogg-COPYING dist/ww2ogg-COPYING.txt
(cd dist && zip -q -9 "shredline-$VERSION-windows.zip" shredline.exe bravura-OFL.txt chakrapetch-OFL.txt ww2ogg-COPYING.txt && rm shredline.exe bravura-OFL.txt chakrapetch-OFL.txt ww2ogg-COPYING.txt)

# Linux: linked to look beside itself for libSDL3.
rm -f build/shredline
nice -n 19 make -j4 build/shredline LDFLAGS='-Wl,-rpath,\$$ORIGIN'
L=dist/shredline-$VERSION-linux-x86_64
mkdir -p "$L"
cp build/shredline "$L/" && strip "$L/shredline"
cp -L "$(ldconfig -p | awk '/libSDL3\.so\.0 / {print $NF; exit}')" "$L/libSDL3.so.0"
cp README.md res/bravura-OFL.txt res/chakrapetch-OFL.txt "$L/"
cp res/ww2ogg-COPYING "$L/ww2ogg-COPYING.txt"
mkdir -p "$L/fonts" && cp build/fonts/ChakraPetch-Bold.ttf "$L/fonts/"
nice -n 19 make wembooks
mkdir -p "$L/wwise" && cp build/wwise/packed_codebooks_aoTuV_603.bin "$L/wwise/"
tar -C dist -czf "$L.tar.gz" "$(basename "$L")" && rm -rf "$L"
rm -f build/shredline  # the next make relinks the ordinary build
ls -la dist
