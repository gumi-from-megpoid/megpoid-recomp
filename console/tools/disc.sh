#!/bin/bash
# The game's files as a console wants them, in a folder: what it reads of the disc, with the songs and the movie
# converted (convert.sh). Nothing of it may be given to others.
#   console/tools/disc.sh <folder>
set -eu
TO=${1:?a folder}
mkdir -p "$TO"
TO=$(cd "$TO" && pwd)
cd "$(dirname "$0")/../.."
console/tools/convert.sh
copy() { mkdir -p "$(dirname "$2")"; [ "$2" -nt "$1" ] || cp -c "$1" "$2" 2>/dev/null || cp "$1" "$2"; }
D=build/disc C=build/console/usrdir
(cd "$D" && find UMD_DATA.BIN PSP_GAME/PARAM.SFO PSP_GAME/ICON0.PNG PSP_GAME/USRDIR -type f ! -name .DS_Store ! -name 'STATIC.*' ! -name OPENING.PMF) | while read -r f; do copy "$D/$f" "$TO/$f"; done
for f in STATIC.ZIP STATIC.IDX; do copy "$C/$f" "$TO/PSP_GAME/USRDIR/$f"; done
copy "$C/OPENING.PMF" "$TO/PSP_GAME/USRDIR/MOVIES/PSP/OPENING.PMF"
