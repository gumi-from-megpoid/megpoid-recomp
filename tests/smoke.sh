#!/bin/sh
# Recompile, build and run the synthetic module, then check what it drew. Needs no game files.
#   tests/smoke.sh [--window]     --window shows it on screen instead of running hidden
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/build/smoke
mkdir -p "$OUT"
python3 "$ROOT/tests/make_smoke_elf.py" "$OUT/smoke.elf"
"$ROOT/tools/build.sh" "$OUT/smoke.elf" "$OUT" >"$OUT/build.log" 2>&1 || { tail -40 "$OUT/build.log"; exit 1; }
[ "${1:-}" = --window ] || export SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy
rm -f "$OUT/data/last_frame.ppm"
"$OUT/Megpoid the Music#.app/Contents/MacOS/Megpoid the Music#" "$OUT/smoke.elf" "$OUT" "$OUT/data" 3 2>"$OUT/run.log" || { cat "$OUT/run.log"; exit 1; }
python3 - "$OUT" <<'P'
import re, sys
out = sys.argv[1]
log = open(out + "/run.log").read()
head, pixels = open(out + "/data/last_frame.ppm", "rb").read().split(b"\n255\n", 1)
assert head == b"P6\n480 272" and pixels == bytes([0xC0, 0x60, 0x20]) * (480 * 272), "wrong picture"
frames = int(re.search(r"vblanks (\d+)", log)[1])
assert 150 <= frames <= 190, f"{frames} vblanks in 3 s, expected about 180"
assert "bad memory accesses 0  dispatch misses 0  unimplemented firmware calls 0" in log, "errors in the run"
print(f"smoke: passed ({frames} vblanks in 3 s)")
P
