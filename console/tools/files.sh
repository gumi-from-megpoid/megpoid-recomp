#!/bin/bash
# What makes the game's files ready for the consoles (files.c): build/console/files. With the tables of the English it has.
set -eu
cd "$(dirname "$0")/../.."
OUT=build/console/english D=build/deps/mac-arm64
[ "$(uname -m)" = arm64 ] || D=build/deps/mac-x64
OF="console/tools/files.c console/tools/files.sh console/tools/convert.c console/tools/pictures.c console/tools/narrow.py src/host/art.c src/host/archive.c src/host/bimv.c src/host/enlarge.c src/port/port.c
    src/text/english.tsv src/text/pictures.tsv src/art/art.tsv src/art/logo.h tools/make_tables.py"
[ -f build/console/files ] && [ -z "$(find $OF -newer build/console/files)" ] && exit 0
mkdir -p $OUT
python3 -I console/tools/narrow.py src/text/english.tsv $OUT/english.tsv
python3 -I tools/make_tables.py $OUT/english.h $OUT/art_table.h $OUT/english.tsv src/text/pictures.tsv src/art/art.tsv
python3 -I tools/make_sjis.py $OUT/sjis_table.h
cc -O2 -Wall -Wno-unused-function -I$OUT -I"$D/include" -Ithird_party/psprecomp/include -o build/console/files.new console/tools/{files,convert,pictures}.c src/host/{archive,bimv,enlarge}.c src/port/{port,cg_apple}.c \
    -L"$D/lib" -lswscale -lavcodec -lswresample -lavutil $(sed -n 's/^Libs: .*-lSDL3/-lSDL3/p' "$D/lib/pkgconfig/sdl3.pc") -framework CoreText -framework CoreGraphics -framework ImageIO
mv build/console/files.new build/console/files
