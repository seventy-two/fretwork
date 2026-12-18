#!/bin/sh
# release.sh VERSION WINDOWS_EXE: makes the downloads for a release in
# dist/: the Windows installer and a zip of the exe (built on Windows by
# build.bat, from a folder whose path says nothing about whoever built
# it: imgui's asserts carry their file's full path), and a Linux tarball
# of this machine's build with its SDL3 alongside, found through $ORIGIN.
# VERSION must be the one in src/version.h, and the exe must say it too.
# Needs makensis (apt install nsis) and zip.
set -e
VERSION=$1
EXE=$2
[ -n "$VERSION" ] && [ -f "$EXE" ] || { echo "usage: tools/release.sh VERSION path/to/shredline.exe" >&2; exit 2; }
cd "$(dirname "$0")/.."
HAVE=$(sed -n 's/^#define SHREDLINE_VERSION "\(.*\)"/\1/p' src/version.h)
[ "$VERSION" = "$HAVE" ] || { echo "src/version.h says $HAVE, not $VERSION" >&2; exit 2; }
strings -el "$EXE" | grep -qx "$VERSION" || { echo "$EXE isn't version $VERSION" >&2; exit 2; }
nice -n 19 make -j4 test
rm -rf dist && mkdir -p dist

# Windows.
cp "$EXE" dist/shredline.exe
makensis -V2 -DVERSION="$VERSION" -DEXE="$(pwd)/dist/shredline.exe" -DOUT="$(pwd)/dist/shredline-$VERSION-setup.exe" installer/shredline.nsi
cp res/bravura-OFL.txt res/chakrapetch-OFL.txt dist/
cp res/ww2ogg-COPYING dist/ww2ogg-COPYING.txt
cp res/sonivox-LICENSE dist/sonivox-LICENSE.txt
(cd dist && zip -q -9 "shredline-$VERSION-windows.zip" shredline.exe bravura-OFL.txt chakrapetch-OFL.txt ww2ogg-COPYING.txt sonivox-LICENSE.txt && rm shredline.exe bravura-OFL.txt chakrapetch-OFL.txt ww2ogg-COPYING.txt sonivox-LICENSE.txt)

# Linux: linked to look beside itself for libSDL3, with its soundfont
# and UI font beside it too (not every distribution keeps DejaVu where
# Debian does).
nice -n 19 make fonts wembooks
rm -f build/shredline build/linux/linux/main_linux.o build/linux/src/app.o
nice -n 19 make -j4 build/shredline LDFLAGS='-Wl,-rpath,\$$ORIGIN'
L=dist/shredline-$VERSION-linux-x86_64
mkdir -p "$L"
cp build/shredline "$L/" && strip "$L/shredline"
cp -L "$(ldconfig -p | awk '/libSDL3\.so\.0 / {print $NF; exit}')" "$L/libSDL3.so.0"
cp README.md res/bravura-OFL.txt res/chakrapetch-OFL.txt "$L/"
cp res/ww2ogg-COPYING "$L/ww2ogg-COPYING.txt"
mkdir -p "$L/res" && cp res/sonivox.sf2 "$L/res/" && cp res/sonivox-LICENSE "$L/sonivox-LICENSE.txt"
mkdir -p "$L/fonts" && cp build/fonts/ChakraPetch-Bold.ttf "$L/fonts/"
D=/usr/share/fonts/truetype/dejavu
cp "$D/DejaVuSans.ttf" "$D/DejaVuSans-Bold.ttf" "$L/fonts/" && cp /usr/share/doc/fonts-dejavu-core/copyright "$L/dejavu-LICENSE.txt"
mkdir -p "$L/wwise" && cp build/wwise/packed_codebooks_aoTuV_603.bin "$L/wwise/"
tar -C dist -czf "$L.tar.gz" "$(basename "$L")" && rm -rf "$L"
rm -f build/shredline  # the next make relinks the ordinary build
ls -la dist
