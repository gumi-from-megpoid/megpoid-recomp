#!/bin/sh
# Quick tests of parts of the host, built with the address and undefined behaviour sanitizers.
#   tests/host.sh     what needs the game's own files is left out if they are not in build/disc
set -eu
cd "$(dirname "$0")/.."
OUT=build/tests
DISC=build/disc/PSP_GAME/USRDIR
rm -rf "$OUT"
mkdir -p "$OUT/input" "$OUT/archive" "$OUT/files"
SDL=$(brew --prefix sdl3)
build() { o=$1; shift; clang -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined "$@" -o "$OUT/$o"; }
build bimv_test tests/bimv_test.c src/host/bimv.c
build archive_test tests/archive_test.c src/host/archive.c src/host/bimv.c -lz
build input_test tests/input_test.c src/host/input.c src/host/settings.c -I"$SDL/include" -L"$SDL/lib" -lSDL3
SDL_VIDEO_DRIVER=dummy "$OUT/input_test" "$OUT/input"
if [ ! -f "$DISC/DATA.ZIP" ]; then
    "$OUT/bimv_test"
    echo "archive, model: skipped, no game files"
    exit 0
fi
python3 - "$DISC/DATA.ZIP" "$OUT/files" <<'P'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
for i, f in enumerate(z.infolist()):
    d = z.read(f)
    if d[4:8] == b"BIMV": open(f"{sys.argv[2]}/{i}.bimv", "wb").write(d)
    elif f.filename.upper().endswith(".BMD"): open(f"{sys.argv[2]}/{i}.BMD", "wb").write(d)
P
find "$OUT/files" -name '*.bimv' -print0 | xargs -0 "$OUT/bimv_test"
"$OUT/archive_test" "$DISC" DATA "$OUT/archive"
for i in 0 1 2 3 4 5; do { python3 tests/model_test.py "$OUT/files" $i/6 || echo "model: FAILED"; } >"$OUT/model$i.txt" 2>&1 & done
wait
cat "$OUT"/model?.txt
! grep -q FAILED "$OUT"/model?.txt
