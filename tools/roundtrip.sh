#!/bin/sh
# roundtrip.sh <dir> <outdir> [--regenerate]: saves every tab in dir as .gp
# with build/resave, reads both back with build/dump and lists the files
# whose dumps differ (outdir/differ.txt, a .diff per file).
dir=$1; out=$2; mode=$3
mkdir -p "$out"; : > "$out/differ.txt"; same=0; differ=0; failed=0
for f in "$dir"/*.gp "$dir"/*.gp3 "$dir"/*.gp4 "$dir"/*.gp5 "$dir"/*.gpx; do
    [ -f "$f" ] || continue
    b=$(basename "$f")
    if ! ./build/resave $mode "$f" "$out/x.gp" 2>/dev/null; then failed=$((failed+1)); continue; fi
    ./build/dump "$f" | tail -n +2 > "$out/a.txt" 2>/dev/null
    ./build/dump "$out/x.gp" | tail -n +2 > "$out/b.txt" 2>/dev/null
    if cmp -s "$out/a.txt" "$out/b.txt"; then same=$((same+1)); else
        differ=$((differ+1)); echo "$b $(diff "$out/a.txt" "$out/b.txt" | grep -c '^<')" >> "$out/differ.txt"
        diff "$out/a.txt" "$out/b.txt" > "$out/$b.diff"; fi
done
echo "same $same, differ $differ, failed $failed"
