#!/bin/sh
# shoot.sh <script> [shredline args…]: runs the Linux build under Xvfb,
# muted, on 4 cores, with its own config folder (SHREDLINE_CONFIG, default
# build/shot-config; SHREDLINE_LIBRARY sets the folders the open dialog
# lists); screenshots named in the script (shot X.ppm) become PNGs.
script=$1; shift
export SHREDLINE_CONFIG=${SHREDLINE_CONFIG:-build/shot-config}
timeout 120 taskset -c 0-3 xvfb-run -a -s "-screen 0 1920x1200x24" ./build/shredline --mute --scale 1 --script "$script" "$@"
for f in $(grep '^shot ' "$script" | cut -d' ' -f2); do
    [ -f "$f" ] && python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[1][:-4] + '.png')" "$f" && rm "$f"
done
