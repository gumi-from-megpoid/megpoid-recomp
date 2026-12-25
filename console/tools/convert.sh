#!/bin/bash
# The disc's files as the consoles take them: build/console/usrdir, made once (console/tools/convert.c).
set -eu
cd "$(dirname "$0")/../.."
IN=build/disc/PSP_GAME/USRDIR OUT=build/console/usrdir
console/tools/files.sh
[ -f "$OUT/STATIC.IDX" ] && [ "$OUT/STATIC.IDX" -nt console/tools/convert.c ] && exit 0
time build/console/files convert "$IN" "$OUT"
