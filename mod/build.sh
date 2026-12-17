#!/bin/sh
# Build libNotebook.so for arm64-v8a with the Android NDK (r28c = 28.2.13676358).
# Works with the stock Linux NDK and with a Termux-hosted NDK: the host folder under
# toolchains/llvm/prebuilt is auto-detected.
set -e
# NDK: Android NDK folder. PL: preloader-android's include folder (github.com/LiteLDev/preloader-android).
NDK=${NDK:-${ANDROID_NDK_HOME:-}}
PL=${PL:-../.deps/preloader-android/include}
[ -d "$NDK/toolchains/llvm/prebuilt" ] || { echo "Set NDK to an Android NDK folder (r28c)" >&2; exit 1; }
[ -f "$PL/pl/ModMenu.hpp" ] || { echo "Set PL to preloader-android's include folder" >&2; exit 1; }
HOST=$(ls "$NDK/toolchains/llvm/prebuilt" | head -n 1)
BIN=$NDK/toolchains/llvm/prebuilt/$HOST/bin
OUT=${OUT:-build}
mkdir -p "$OUT"
CXX="$BIN/clang++ --target=aarch64-linux-android28"
$CXX -std=c++20 -fPIC -shared -O2 -I"$PL" -Wl,-soname,libpreloader.so -o "$OUT/libpreloader.so" stub/preloader_stub.cpp
$CXX -std=c++20 -fPIC -shared -O2 -Wall -Wextra -Wno-unused-parameter \
  -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections \
  -I"$PL" -Isrc src/Mod.cpp -o "$OUT/libNotebook.so" \
  -L"$OUT" -lpreloader -llog -landroid -lz -static-libstdc++ \
  -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,-soname,libNotebook.so
"$BIN/llvm-strip" --strip-unneeded "$OUT/libNotebook.so"
ls -la "$OUT/libNotebook.so"
