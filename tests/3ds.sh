#!/bin/bash
# The 3DS version's test build (SCRIPT=1 tools/3ds.sh) in the emulator Azahar, in a new folder of its own each time.
#   tests/3ds.sh <name> <most seconds> [<seconds>:<button>|<seconds>:shot|<seconds>:quit ...]
# (slider0 to slider10: that of a New 3DS. x2020: the buttons of that number, together; touch160,120: there on the lower screen. A shot is of both screens.)
# LANGUAGE=english or japanese: of the lower screen.
# leaves build/test/3ds/<name>/{log.txt,sheet.png} and prints the log's end. SAVE: a folder with PSP/ in it for the
# Memory Stick; a copy is used. NEW=false: an original 3DS. LOG: lines to print. COLS, STEP: of the sheet.
# Sound needs a console's dspfirm.cdc in this repository's folder. DSP=1: the emulator runs that program itself, slowly.
# BIN: another program than the test build, such as the one that is given out; it takes no script.
# ALONE=1: without the help of a second processor.
# ALL=1: every song is open, nobody fails, and notes are hit.
# GDB=<port>: waits for a debugger there.
# RECORD=1: what is seen and heard, in <name>/record.mkv
set -u
R=$(cd "$(dirname "$0")/.." && pwd); N=${1:?a name}; T=${2:?seconds}; shift 2
O=$R/build/test/3ds/$N; H=$O/home$$; U="$H/Library/Application Support/Azahar"; G="$U/sdmc/3ds/Megpoid the Music#"
# One at a time (2.7 GB each), and none while the computer is short of memory.
[ "$(sysctl -n kern.memorystatus_level)" -ge 40 ] || { echo "$N: not started, less than 40% of the memory is free"; exit 3; }
L=$R/build/test/3ds.lock; mkdir -p "$R/build/test"
if [ -f "$L" ] && kill -0 "$(cat "$L")" 2>/dev/null; then echo "$N: not started, another test runs"; exit 3; fi
echo $$ > "$L"
rm -rf "${O:?}"; mkdir -p "$G/data/ms" "$U/config"
ln -s "$R/build/console/disc" "$G/disc"
[ -z "${SAVE:-}" ] || cp -R "$SAVE/PSP" "$G/data/ms/"
cp "${BIN:-$R/build/console/3ds/megpoid-script.3dsx}" "$H/t.3dsx"
sed "s|^is_new_3ds=.*|is_new_3ds=${NEW:-true}|; s|^is_new_3ds.default=.*|is_new_3ds\\\\default=false|" "$R/tests/azahar.ini" > "$U/config/qt-config.ini"
[ ! -f "$R/dspfirm.cdc" ] || cp "$R/dspfirm.cdc" "$U/sdmc/3ds/"
printf '\n[Audio]\naudio_emulation=%s\naudio_emulation\\default=false\nvolume=0\nvolume\\default=false\n' "${DSP:-0}" >> "$U/config/qt-config.ini"
[ -z "${GDB:-}" ] || printf '\n[Debugging]\nuse_gdbstub=true\nuse_gdbstub\\default=false\ngdbstub_port=%s\ngdbstub_port\\default=false\n' "$GDB" >> "$U/config/qt-config.ini"
[ -z "${LANGUAGE:-}" ] || touch "$G/$LANGUAGE"
[ -z "${ALONE:-}" ] || touch "$G/alone"
[ -z "${ALL:-}" ] || touch "$G/all"
for a in "$@"; do
    case ${a#*:} in start) b=8;; select) b=1;; circle) b=2000;; cross) b=4000;; triangle) b=1000;; square) b=8000;; up) b=10;; down) b=40;; left) b=80;; right) b=20;; l) b=100;; r) b=200;;
        shot) b=FFFFFFFF;; quit) b=40000000;; touch*) p=${a#*:touch}; b=$(printf "1%04x%03x" "${p%,*}" "${p#*,}");; fine?) b=2000000${a#*:fine};; slider*) b=$(printf 3%07x "${a#*:slider}");; x*) b=${a#*:x};; *) echo "what is $a?"; exit 2;; esac
    echo "${a%%:*} $b"
done > "$G/script.txt"
# It has to be nobody's child: started by another program it puts up a warning and waits.
(HOME=$H CFFIXED_USER_HOME=$H TMPDIR=$H/ "$R"/build/toolchains/azahar/azahar-*/Azahar.app/Contents/MacOS/azahar ${RECORD:+--dump-video "$O/record.mkv"} "$H/t.3dsx" > "$H/out.txt" 2>&1 & echo $! > "$H/pid")
P=$(cat "$H/pid"); SECONDS=0
trap 'kill -9 "$P" 2>/dev/null' EXIT                      # it never outlives this
python3 "$R/console/tools/guard.py" "$P" "${MOST:-6}" "$O/memory.log" & W=$!
while [ $SECONDS -lt "$T" ] && kill -0 "$P" 2>/dev/null && ! grep -q "script ends" "$G/log.txt" 2>/dev/null; do sleep 0.5; done
sleep 1; kill -9 "$P" 2>/dev/null; wait $W
cp "$G/log.txt" "$O/log.txt"
tail -n "${LOG:-5}" "$O/log.txt" | cut -c1-250
ls "$G"/shot*.bin >/dev/null 2>&1 && python3 "$R/console/tools/sheet.py" "$O/sheet.png" "${COLS:-3}" "${STEP:-2}" "$G"/shot*.bin
echo "$N: ${SECONDS} s, accesses to nowhere: $(grep -c Unmapped "$U/log/azahar_log.txt")"
[ -n "${KEEP:-}" ] || rm -rf "${G:?}"/shot*.bin "${H:?}/t.3dsx"
