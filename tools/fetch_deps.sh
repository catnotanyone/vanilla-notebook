#!/bin/sh
# Fetches what the checks need that is not in the repo, into ../.deps (kept out of git):
#   .deps/preloader-android   the Levi Preloader headers (github.com/LiteLDev/preloader-android), also used by mod/build.sh
#   .deps/jni                 jni.h + jni_md.h from OpenJDK, only so Mod.cpp can be syntax-checked on a normal computer
# Needs git and curl. Safe to run again.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEPS="$ROOT/.deps"
mkdir -p "$DEPS/jni"
if [ ! -f "$DEPS/preloader-android/include/pl/ModMenu.hpp" ]; then
  git clone --depth 1 https://github.com/LiteLDev/preloader-android "$DEPS/preloader-android"
fi
BASE=https://raw.githubusercontent.com/openjdk/jdk/master/src/java.base
[ -f "$DEPS/jni/jni.h" ] || curl -fsSL -o "$DEPS/jni/jni.h" "$BASE/share/native/include/jni.h"
[ -f "$DEPS/jni/jni_md.h" ] || curl -fsSL -o "$DEPS/jni/jni_md.h" "$BASE/unix/native/include/jni_md.h"
echo "deps ready in $DEPS"
