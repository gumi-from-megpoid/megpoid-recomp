#!/bin/bash
# The PS2 version's test build (SCRIPT=1 console/ps2/build.sh) in the emulator Play!, which needs no BIOS.
#   tests/ps2.sh <name> <most seconds> [<seconds>:<button>|<seconds>:x<number>|<seconds>:shot|<seconds>:quit ...]
# leaves build/test/ps2/<name>/{log.txt,sheet.png}. SAVE: a folder with PSP/ in it for the player's files; a copy is used.
set -u
R=$(cd "$(dirname "$0")/.." && pwd); N=${1:?a name}; T=${2:?seconds}; shift 2
O=$R/build/test/ps2/$N; C="$O/Play Data Files/vfs/host/MEGPOID"
[ "$(sysctl -n kern.memorystatus_level)" -ge 40 ] || { echo "$N: not started, less than 40% of the memory is free"; exit 3; }
L=$R/build/test/3ds.lock; mkdir -p "$R/build/test"         # one emulator at a time, whichever
if [ -f "$L" ] && kill -0 "$(cat "$L")" 2>/dev/null; then echo "$N: not started, another test runs"; exit 3; fi
echo $$ > "$L"
rm -rf "${O:?}"; mkdir -p "$C"; touch "$O/portable.txt"
printf '<Config><Preference Name="%s" Type="integer" Value="1"/><Preference Name="%s" Type="boolean" Value="true"/><Preference Name="%s" Type="boolean" Value="false"/></Config>\n' video.gshandler renderer.ramreads.enabled ui.pausewhenfocuslost > "$O/Play Data Files/config.xml"   # the renderer that can give its pictures back; and it is not to stop when its window is not in front
[ -z "${SAVE:-}" ] || { mkdir -p "$C/ms"; cp -R "$SAVE/PSP" "$C/ms/"; }
"$R/console/ps2/iso.sh" "$R/build/console/ps2/megpoid-script.elf" "${DISC:-$R/dist/3ds/3ds/Megpoid the Music#/disc}" "$O/t.iso" > "$O/iso.txt" || exit 1
for a in "$@"; do
    case ${a#*:} in start) b=8;; select) b=1;; circle) b=2000;; cross) b=4000;; triangle) b=1000;; square) b=8000;; up) b=10;; down) b=40;; left) b=80;; right) b=20;; l) b=100;; r) b=200;;
        shot) b=FFFFFFFF;; quit) b=40000000;; x*) b=${a#*:x};; *) echo "what is $a?"; exit 2;; esac
    echo "${a%%:*} $b"
done > "$C/script.txt"
(cd "$O" && exec "$R/build/toolchains/play/Play.app/Contents/MacOS/Play" --disc "$O/t.iso" > "$O/out.txt" 2>&1) & P=$!; SECONDS=0
trap 'kill -9 "$P" 2>/dev/null' EXIT
python3 "$R/console/tools/guard.py" "$P" "${MOST:-6}" "$O/memory.log" & W=$!
while [ $SECONDS -lt "$T" ] && kill -0 "$P" 2>/dev/null && ! grep -q "threads [0-9]*$" "$C/log.txt" 2>/dev/null; do sleep 0.5; done
sleep 1; kill -9 "$P" 2>/dev/null; wait $W 2>/dev/null
[ -f "$C/log.txt" ] && cp "$C/log.txt" "$O/log.txt" && tail -n "${LOG:-5}" "$O/log.txt" | cut -c1-250
ls "$C"/shot*.bin >/dev/null 2>&1 && python3 "$R/console/tools/sheet.py" "$O/sheet.png" "${COLS:-3}" "${STEP:-2}" "$C"/shot*.bin
echo "$N: ${SECONDS} s"
rm -f "${O:?}/t.iso" "${C:?}"/shot*.bin
