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
mkdir -p "$OUT/tables"
python3 -I tools/make_sjis.py "$OUT/tables/sjis_table.h"
PORT="src/port/port.c -I$OUT/tables -I$SDL/include -L$SDL/lib -lSDL3"
build() { o=$1; shift; clang -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined "$@" -o "$OUT/$o"; }
build bimv_test tests/bimv_test.c src/host/bimv.c
build page_test tests/page_test.c src/host/page.c src/host/bimv.c
build archive_test tests/archive_test.c src/host/archive.c src/host/bimv.c $PORT -lz
build input_test tests/input_test.c src/host/input.c src/host/settings.c $PORT
build osk_test tests/osk_test.c src/host/osk_text.c $PORT
build link_test tests/link_test.c src/host/link.c src/port/net.c src/port/crypt.c $PORT
build knock_test tests/knock_test.c src/port/net.c src/port/crypt.c $PORT
build scores_test tests/scores_test.c src/host/scores_text.c $PORT
build port_test tests/port_test.c src/port/crypt.c $PORT
build match_test tests/match_test.c src/host/match.c src/host/bench_steps.c
clang -c -std=gnu11 -O1 -Ithird_party/psprecomp/include -Dpsp_vtfm=toolkit_vtfm third_party/psprecomp/src/vfpu.c -o "$OUT/vfpu.o"
build vtfm_test tests/vtfm_test.c src/host/vtfm.c "$OUT/vfpu.o" -Ithird_party/psprecomp/include
"$OUT/vtfm_test"
"$OUT/match_test"
"$OUT/port_test"
"$OUT/scores_test"
"$OUT/osk_test"
"$OUT/knock_test"
# Four copies and a host, over connections from good to bad.
{ "$OUT/link_test" 0 0 0 || echo "link: FAILED"; } >"$OUT/link0.txt" 2>&1 &
{ "$OUT/link_test" 100 20 3 || echo "link: FAILED"; } >"$OUT/link1.txt" 2>&1 &
{ "$OUT/link_test" 200 80 15 || echo "link: FAILED"; } >"$OUT/link2.txt" 2>&1 &
wait
cat "$OUT"/link?.txt
! grep -q FAILED "$OUT"/link?.txt || exit 1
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
find "$OUT/files" -name '*.bimv' -print0 | xargs -0 "$OUT/page_test"
"$OUT/archive_test" "$DISC" DATA "$OUT/archive"
for i in 0 1 2 3 4 5; do { python3 tests/model_test.py "$OUT/files" $i/6 || echo "model: FAILED"; } >"$OUT/model$i.txt" 2>&1 & done
wait
cat "$OUT"/model?.txt
! grep -q FAILED "$OUT"/model?.txt
