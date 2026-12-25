#!/bin/bash
# What a finished build has beside the program: the fonts, and the game's own files. They are copied without
# taking room where the disk can do that. Nothing of it may be given to others.
#   tools/game_files.sh <folder>
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TO=${1:?a folder}
copy() { cp -Rc "$1" "$2" 2>/dev/null || cp -R "$1" "$2"; }
mkdir -p "$TO/game"
[ -e "$TO/fonts" ] || copy "$ROOT/assets/fonts" "$TO/fonts"
[ -e "$TO/game/disc" ] || copy "$ROOT/build/disc" "$TO/game/disc"
cp "$ROOT/build/game/prepared.elf" "$TO/game/prepared.elf"
# The words of the songs in Latin letters are made with the Mac's dictionary; other systems have none.
[ -e "$TO/game/lyrics" ] || [ ! -d "$ROOT/data/lyrics" ] || copy "$ROOT/data/lyrics" "$TO/game/lyrics"
find "$TO" -name .DS_Store -delete
