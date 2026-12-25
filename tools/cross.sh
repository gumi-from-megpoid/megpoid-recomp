#!/bin/bash
# Build the game for one system, of the C that tools/build.sh made: build/out/<system>. PLAYER=1 builds the program that
# has nothing of the game in it, for tools/installer.sh, and the recompiler that goes with it: build/player/<system>.
#   tools/cross.sh <system> [target]     systems: see tools/deps.sh, which comes first
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SYSTEM=$1
OUT=$ROOT/build/out/$SYSTEM
[ -z "${PLAYER:-}" ] || OUT=$ROOT/build/player/$SYSTEM
PATH=$PATH:$ROOT/build/venv/bin
[ -d "$ROOT/build/deps/$SYSTEM/lib" ] || { echo "first: tools/deps.sh $SYSTEM"; exit 1; }
[ -n "${PLAYER:-}" ] || [ -f "$ROOT/build/game/generated/megpoid_register.c" ] || { echo "first: tools/build.sh"; exit 1; }
WITH=()
case $SYSTEM in
mac-x64) WITH=(-DCMAKE_OSX_ARCHITECTURES=x86_64) ;;
mac-arm64) WITH=(-DCMAKE_OSX_ARCHITECTURES=arm64) ;;
android-arm64)
    WITH=(-DCMAKE_TOOLCHAIN_FILE="$(echo "$ROOT"/build/toolchains/android-sdk/ndk/*)/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26) ;;
ios-*)
    . "$ROOT/tools/xcode.sh"
    WITH=(-DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$SYSTEM.cmake") ;;
*) WITH=(-DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$SYSTEM.cmake") ;;
esac
mkdir -p "$OUT"
TARGETS=(megpoid)
if [ -n "${PLAYER:-}" ]; then
    WITH+=(-DMEGPOID_PLAYER=ON)
    case $SYSTEM in ios-*|android-*) ;; *) TARGETS+=(allegrexrecomp console_files) ;; esac
fi
[ -z "${2:-}" ] || TARGETS=("$2")
cmake -S "$ROOT" -B "$OUT" -G Ninja -DCMAKE_BUILD_TYPE=Release -DMEGPOID_GEN_DIR="$ROOT/build/game/generated" -DMEGPOID_DEPS="$ROOT/build/deps/$SYSTEM" \
    "${WITH[@]}" >"$OUT/configure.log" 2>&1 || { tail -20 "$OUT/configure.log"; exit 1; }
cmake --build "$OUT" ${JOBS:+-j $JOBS} --target "${TARGETS[@]}" >"$OUT/build.log" 2>&1 || { grep -E "error|undefined|FAILED" "$OUT/build.log" | head -${LINES_SHOWN:-40}; exit 1; }
echo "$SYSTEM: built"
