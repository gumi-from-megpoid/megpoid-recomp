#!/bin/sh
# Recompile a decrypted executable and build the game.
#
#   tools/build.sh <decrypted elf> [build dir]
#
# Needs a C compiler, SDL3 and FFmpeg (brew install sdl3 ffmpeg, or tools/deps.sh). CMake and Ninja are taken from PATH, or else
# from a Python environment made once in build/venv. The generated C is derived from the game:
# it stays in the build directory and must not be shared.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ $# -ge 1 ] || { sed -n '2,8p' "$0"; exit 2; }
ELF=$1
OUT=${2:-$ROOT/build/game}

case $(head -c 4 "$ELF" | od -An -tx1 | tr -d ' ') in
    7f454c46) ;;
    7e505350) echo "$ELF is still encrypted (~PSP). A decrypted ELF is needed: see README.md." >&2; exit 1 ;;
    *) echo "$ELF is not an ELF." >&2; exit 1 ;;
esac

PATH=$PATH:$ROOT/build/venv/bin
if ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
    python3 -m venv "$ROOT/build/venv"
    "$ROOT/build/venv/bin/pip" -q install cmake ninja
fi

[ -f "$ROOT/build/icons/icon.png" ] || python3 -I "$ROOT/tools/make_icons.py" "$ROOT/appicon.jpg" "$ROOT/build/icons"
GEN=$OUT/generated
mkdir -p "$GEN"
cmake -S "$ROOT" -B "$OUT" -G Ninja -DCMAKE_BUILD_TYPE=Release >"$OUT/configure.log"
cmake --build "$OUT" --target allegrexrecomp
RECOMP=$OUT/third_party/psprecomp/tools/allegrexrecomp/allegrexrecomp
python3 -I "$ROOT/tools/prepare_elf.py" "$ELF" "$OUT/prepared.elf"
"$RECOMP" emit "$OUT/prepared.elf" "$GEN" megpoid
python3 -I "$ROOT/tools/fix_generated.py" "$OUT/prepared.elf" "$GEN"
cmake -S "$ROOT" -B "$OUT" >"$OUT/configure.log"
cmake --build "$OUT" --target megpoid
echo "built $OUT/Megpoid the Music#.app"
