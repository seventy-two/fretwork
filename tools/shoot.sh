#!/bin/sh
# shoot.sh <script> [fretwork args…]: runs the Linux build under Xvfb,
# muted, on 4 cores, with a test config folder; screenshots named in the
# script (shot X.ppm) are turned into PNGs.
script=$1; shift
export FRETWORK_CONFIG=${FRETWORK_CONFIG:-$HOME/fwtest/config}
export FRETWORK_LIBRARY=${FRETWORK_LIBRARY:-$HOME/fwtabs}
timeout 120 taskset -c 0-3 xvfb-run -a -s "-screen 0 1920x1200x24" ./build/fretwork --mute --scale 1 --script "$script" "$@"
for f in $(grep '^shot ' "$script" | cut -d' ' -f2); do
    [ -f "$f" ] && python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[1][:-4] + '.png')" "$f" && rm "$f"
done
