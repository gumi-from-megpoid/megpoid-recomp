#!/bin/bash
# What of the English a console has ready made: build/console/english/pictures.s (console/tools/pictures.c, on a Mac) and
# english.h, its text. Made of the game's pictures: not to be given to others, as the game's files are not.
set -eu
cd "$(dirname "$0")/../.."
OUT=build/console/english
console/tools/files.sh
[ -f $OUT/pictures.s ] && [ $OUT/pictures.s -nt build/console/files ] && exit 0
mkdir -p $OUT/look
MEGPOID_RESOURCES=$PWD/assets build/console/files pictures build/disc/PSP_GAME/USRDIR $OUT/pictures.new $OUT/look > $OUT/pictures.txt
tail -1 $OUT/pictures.txt
mv $OUT/pictures.new $OUT/pictures.s
