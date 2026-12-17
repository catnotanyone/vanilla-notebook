#!/bin/sh
# Everything that can be checked without the Android NDK or a device:
#   1. the host tests (mod/tests/host_test.cpp: model, storage, text box, bitmap font, pack layers, the book screen)
#   2. the same tests under AddressSanitizer + UndefinedBehaviorSanitizer (skipped if the compiler lacks them)
#   3. a syntax check of mod/src/Mod.cpp against the real preloader headers (needs tools/fetch_deps.sh once)
#   4. a dry run of mod/package.py with a dummy libNotebook.so, listing what the .levipack would contain
# Usage: tools/check.sh [--quick]     --quick runs only step 1.   CXX=clang++ tools/check.sh   to pick the compiler.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MOD="$ROOT/mod"
CXX=${CXX:-$(command -v g++ || command -v clang++)}
[ -n "$CXX" ] || { echo "no C++ compiler found (install g++ or clang++)" >&2; exit 1; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
FLAGS="-std=c++20 -Wall -Wextra -I$MOD/src -I$MOD/third_party"

echo "== 1. host tests"
$CXX $FLAGS -O1 "$MOD/tests/host_test.cpp" -o "$TMP/host_test" -lz
"$TMP/host_test"
[ "$1" = "--quick" ] && exit 0

echo "== 2. host tests with sanitizers"
if $CXX $FLAGS -O1 -g -fsanitize=address,undefined "$MOD/tests/host_test.cpp" -o "$TMP/host_test_san" -lz 2>"$TMP/san.log"; then
  "$TMP/host_test_san"
else
  echo "(skipped: this compiler cannot build with -fsanitize=address,undefined)"
fi

echo "== 3. Mod.cpp syntax check"
PL=${PL:-$ROOT/.deps/preloader-android/include}
JNI="$ROOT/.deps/jni"
if [ -f "$PL/pl/ModMenu.hpp" ] && [ -f "$JNI/jni.h" ]; then
  $CXX -std=c++20 -fsyntax-only -Wall -Wextra -Wno-unused-parameter \
    -I"$ROOT/tools/fake_android" -I"$JNI" -I"$PL" -I"$MOD/src" "$MOD/src/Mod.cpp"
  echo "ok"
else
  echo "(skipped: run tools/fetch_deps.sh first)"
fi

echo "== 4. packaging dry run"
MADE=""
if [ ! -f "$MOD/build/libNotebook.so" ]; then
  mkdir -p "$MOD/build" && echo dummy > "$MOD/build/libNotebook.so" && MADE=1
fi
python3 "$MOD/package.py" "$TMP/Notebook.levipack"
[ -n "$MADE" ] && rm -rf "$MOD/build"
python3 - "$TMP/Notebook.levipack" <<'PY'
import sys, zipfile
names = zipfile.ZipFile(sys.argv[1]).namelist()
print(len(names), "files;", sum(1 for n in names if "/textures/notebook/" in n), "art files;",
      "font:", any(n.endswith("font/default8.png") for n in names), "sounds:", sum(1 for n in names if n.endswith(".wav")),
      "| no menu screens:", not any("pause_screen" in n or "start_screen" in n for n in names))
PY
echo "== 5. generated files"
python3 "$ROOT/tools/dex/make_dex.py" --verify
echo "all checks done"
