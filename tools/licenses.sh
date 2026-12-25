#!/bin/bash
# The licences of what is in a player's version: licenses.sh <folder> [kit]; with "kit" those of the tools for a computer too.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TO=$1 T=$ROOT/build/toolchains DL=$ROOT/build/licenses
mkdir -p "$TO" "$DL"
get() { [ -s "$DL/$1" ] || { curl -fL --no-progress-meter --retry 3 -o "$DL/$1.part" "$2"; mv "$DL/$1.part" "$DL/$1"; }; cp "$DL/$1" "$TO/"; }
cp "$ROOT/platform/licenses/THIRD-PARTY.txt" "$TO/"
cp "$ROOT/third_party/psprecomp/LICENSE" "$TO/psprecomp.txt"
cp "$ROOT/third_party/plutovg/LICENSE" "$TO/PlutoVG.txt"
cp "$T/sdl3-src/LICENSE.txt" "$TO/SDL.txt"
cp "$T/ffmpeg-src/COPYING.LGPLv2.1" "$TO/LGPL-2.1.txt"
cp "$ROOT/assets/fonts/OFL.txt" "$TO/"
[ -n "${2:-}" ] || exit 0
cp "$T/ffmpeg-src/COPYING.GPLv3" "$TO/GPL-3.txt"
cp "$T/ffmpeg-src/COPYING.LGPLv3" "$TO/LGPL-3.txt"
cp "$T/ps2dev/ps2dev/ps2sdk/LICENSE" "$TO/PS2SDK.txt"
get Zig.txt https://codeberg.org/ziglang/zig/raw/branch/master/LICENSE
get LLVM.txt https://raw.githubusercontent.com/llvm/llvm-project/main/LICENSE.TXT
get Python.txt https://raw.githubusercontent.com/python/cpython/3.13/LICENSE
get GCC-RUNTIME-EXCEPTION.txt https://raw.githubusercontent.com/gcc-mirror/gcc/master/COPYING.RUNTIME
get newlib.txt https://raw.githubusercontent.com/ps2dev/newlib/ee-v4.5.0/COPYING.NEWLIB
get zlib.txt https://raw.githubusercontent.com/devkitPro/citro3d/master/LICENSE
