#!/bin/sh
# Renders the notebook screen to PNG files without a phone: tools/out/preview_<scenario>.png
#   tools/preview.sh [scenario ...] [-s WIDTHxHEIGHT]      scenarios: book editing empty books name (default: all)
# Needs a C++ compiler, zlib and Python with Pillow.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MOD="$ROOT/mod"
PACK="$MOD/resources/minecraft_resource_packs/notebook"
CXX=${CXX:-$(command -v g++ || command -v clang++)}
SIZE=1600x720
SCENARIOS=""
while [ $# -gt 0 ]; do
  case "$1" in
    -s) SIZE=$2; shift 2 ;;
    *) SCENARIOS="$SCENARIOS $1"; shift ;;
  esac
done
[ -n "$SCENARIOS" ] || SCENARIOS="book editing empty books name"
W=${SIZE%x*}; H=${SIZE#*x}
OUT="$ROOT/tools/out"
mkdir -p "$OUT"
$CXX -std=c++20 -O1 -I"$MOD/src" -I"$MOD/third_party" "$ROOT/tools/preview/preview_ops.cpp" -o "$OUT/preview_ops" -lz
for s in $SCENARIOS; do
  "$OUT/preview_ops" "$s" "$W" "$H" "$PACK" > "$OUT/ops_$s.tsv"
  python3 "$ROOT/tools/preview/render.py" "$OUT/ops_$s.tsv" "$OUT/preview_$s.png" "$W" "$H" "$PACK"
  echo "tools/out/preview_$s.png"
done
