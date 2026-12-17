#!/bin/sh
# writecheck.sh <dir> <outdir> [--regenerate]: saves every tab in dir as
# .gp with build/resave and has alphaTab read both, so a reader that isn't
# ours checks the writer: lists the files alphaTab sees differently.
dir=$1; out=$2; mode=${3:-}
here=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"; : > "$out/differ.txt"; same=0; differ=0; failed=0
for f in "$dir"/*.gp "$dir"/*.gp3 "$dir"/*.gp4 "$dir"/*.gp5 "$dir"/*.gpx; do
    [ -f "$f" ] || continue
    b=$(basename "$f")
    node "$here/tools/ref/dump.mjs" "$f" 2>&1 | grep -v -e '^\[AlphaTab\]' -e '^F ' > "$out/a.txt"
    grep -q '^E ' "$out/a.txt" && continue   # alphaTab can't read the original either
    if ! "$here/build/resave" $mode "$f" "$out/x.gp" 2>/dev/null; then failed=$((failed+1)); echo "$b failed" >> "$out/differ.txt"; continue; fi
    node "$here/tools/ref/dump.mjs" "$out/x.gp" 2>&1 | grep -v -e '^\[AlphaTab\]' -e '^F ' > "$out/b.txt"
    if cmp -s "$out/a.txt" "$out/b.txt"; then same=$((same+1)); else
        differ=$((differ+1)); echo "$b $(diff "$out/a.txt" "$out/b.txt" | grep -c '^<')" >> "$out/differ.txt"
        diff "$out/a.txt" "$out/b.txt" > "$out/$b.diff"; fi
done
echo "same $same, differ $differ, failed $failed"
