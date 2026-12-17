#!/bin/sh
# compare.sh <dir> <outdir>: dumps every tab in dir with build/dump and
# alphaTab, and lists the files whose dumps differ (diffs in outdir).
set -u
dir=$1; out=$2
mkdir -p "$out"
here=$(cd "$(dirname "$0")/../.." && pwd)
same=0; differ=0
: > "$out/differ.txt"
for f in "$dir"/*; do
  b=$(basename "$f")
  "$here/build/dump" "$f" > "$out/ours.txt" 2>/dev/null
  # alphaTab warns on stderr about things it reads fine: not a difference.
  node "$here/tools/ref/dump.mjs" "$f" > "$out/ref.txt" 2>/dev/null
  if cmp -s "$out/ours.txt" "$out/ref.txt"; then same=$((same+1)); else
    differ=$((differ+1)); echo "$b $(diff "$out/ref.txt" "$out/ours.txt" | grep -c '^[<>]')" >> "$out/differ.txt"
    diff "$out/ref.txt" "$out/ours.txt" > "$out/$b.diff"
  fi
done
echo "same $same, differ $differ"
