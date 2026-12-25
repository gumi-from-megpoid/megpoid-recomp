#!/bin/bash
# Plays a song by itself at several frame rates at once, with no window, and checks that the icons of the rhythm game
# move evenly over the screen, and with the same delay to the music at each of them.
#   tests/notes.sh [rate:display's Hz:SET_FPS ...]      needs the game built and a saved game: a copy of the one in
#                                                        data/ms, or in SAVE. Takes about 40 seconds
# KEEP=<dir> keeps what it wrote. SONG="<difficulty> <song>" plays another.
set -u
cd "$(dirname "$0")/.."
OUT=${KEEP:-$(mktemp -d)}
mkdir -p "$OUT"
one() {
    local rate=$1 hz=$2 set=$3 song=${SONG:-$4} d="$OUT/$1-$2"
    rm -rf "$d/ms"
    mkdir -p "$d"
    cp -R "${SAVE:-data/ms}" "$d/ms"
    HIDDEN=1 MEGPOID_HZ=$hz MEGPOID_ICONS="$d/icons.txt" MEGPOID_SONG="$song" MEGPOID_SET="frame_rate=$set unlock_all=1 discord=0" MEGPOID_DATA="$d" \
        MEGPOID_KEYS="3:start 5:start 7:start 9:start 11:circle 13:circle" tools/run.sh "${SECS:-36}" 2>"$d/log.txt"
    { echo "== $rate a second on $hz Hz, song $song"
      python3 -I tests/notes.py "$d/icons.txt" "$rate" || echo FAILED
      grep "bad memory" "$d/log.txt" || echo FAILED: no report; } >"$d/result.txt" 2>&1
}
[ $# -gt 0 ] || set -- 30:60:0 60:60:1 60:144:1 120:120:3 144:144:4 240:240:6
# One song has a single lane, the other three of them, and bars.
songs=("1" "3 5") n=0
for c in "$@"; do IFS=: read -r a b s <<<"$c"; one "$a" "$b" "$s" "${songs[n % 2]}" & n=$((n + 1)); done
wait
cat "$OUT"/*/result.txt
! grep -q FAILED "$OUT"/*/result.txt
