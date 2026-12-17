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
[ -n "$VERSION" ] && [ -f "$EXE" ] || { echo "usage: tools/release.sh VERSION path/to/fretwork.exe" >&2; exit 2; }
cd "$(dirname "$0")/.."
rm -rf dist && mkdir -p dist

# Windows.
cp "$EXE" dist/fretwork.exe
makensis -V2 -DVERSION="$VERSION" -DEXE="$(pwd)/dist/fretwork.exe" -DOUT="$(pwd)/dist/fretwork-$VERSION-setup.exe" installer/fretwork.nsi
(cd dist && zip -q -9 "fretwork-$VERSION-windows.zip" fretwork.exe && rm fretwork.exe)

# Linux: linked to look beside itself for libSDL3.
rm -f build/fretwork
nice -n 19 make -j4 build/fretwork LDFLAGS='-Wl,-rpath,\$$ORIGIN'
L=dist/fretwork-$VERSION-linux-x86_64
mkdir -p "$L"
cp build/fretwork "$L/" && strip "$L/fretwork"
cp -L "$(ldconfig -p | awk '/libSDL3\.so\.0 / {print $NF; exit}')" "$L/libSDL3.so.0"
cp README.md "$L/"
tar -C dist -czf "$L.tar.gz" "$(basename "$L")" && rm -rf "$L"
rm -f build/fretwork  # the next make relinks the ordinary build
ls -la dist
