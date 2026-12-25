#!/bin/bash
# Goes through the song list by itself, with no window, and checks that its rows move evenly, that none of them is
# jumped over, and that every frame is on time.
#   tests/list.sh [way ...]      needs the game built and a saved game: a copy of the one in data/ms, or in SAVE.
#                                Takes about 45 seconds
# KEEP=<dir> keeps what it wrote. APP="<program>" runs one built for players, with MEGPOID_CODE=interp for the slow way.
set -u
cd "$(dirname "$0")/.."
OUT=${KEEP:-$(mktemp -d)}
mkdir -p "$OUT"
way() {
    case $1 in
    down) echo "22-34:down 35-39:up" ;;
    taps) for i in $(seq 0 59); do printf '%d.%d:%s ' $((22 + i / 5)) $((i % 5 * 2)) down; done
          for i in $(seq 0 39); do awk -v i="$i" 'BEGIN { t = 34.5 + i * 0.09; printf "%.2f-%.2f:up ", t, t + 0.045 }'; done ;;
    turns) for i in $(seq 0 39); do awk -v i="$i" 'BEGIN { t = 22 + i * 0.23; printf "%.2f-%.2f:%s ", t, t + 0.21, i % 2 ? "up" : "down" }'; done
          echo "32-35:down 33-37:up 37.5:down 38-40:down+up" ;;
    mixed) echo "22-26:down 23:right 23.4:left 24:l 25:r 27-31:up 28-28.5:right 29:l+up 32-35:down+right 36-39:up+left 39.5:r 39.6-41:down" ;;
    esac
}
one() {
    local d="$OUT/$1"
    rm -rf "$d/ms"
    mkdir -p "$d"
    cp -R "${SAVE:-data/ms}" "$d/ms"
    local run=(tools/run.sh)
    [ -z "${APP:-}" ] || run=("$APP" build/game/prepared.elf build/disc "$d")
    HIDDEN=1 MEGPOID_HZ=60 MEGPOID_FRAMES="$d/frames.txt" MEGPOID_ROWS="$d/rows.txt" MEGPOID_SET="unlock_all=1 discord=0 frame_rate=1" \
        MEGPOID_SIZE=1280x720 MEGPOID_LANG=en MEGPOID_NET_OFFLINE=1 MEGPOID_DATA="$d" \
        MEGPOID_KEYS="3:start 5:start 7:start 9:start 11:circle 13:circle 17:circle $(way "$1")" "${run[@]}" 42 2>"$d/log.txt" >&2
    { echo "== $1"; python3 -I tests/list.py "$d/rows.txt" "$d/frames.txt" "$1" || echo FAILED; } >"$d/result.txt" 2>&1
}
[ $# -gt 0 ] || set -- down taps turns mixed
for w in "$@"; do one "$w" & done
wait
for w in "$@"; do cat "$OUT/$w/result.txt"; done
! grep -q FAILED "$OUT"/*/result.txt
