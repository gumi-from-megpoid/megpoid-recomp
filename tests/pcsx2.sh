#!/bin/bash
# The PS2 version's test build (SCRIPT=1 MC=1 console/ps2/build.sh) in PCSX2, which is closer to a PS2 than Play!: from the
# disc image, with a console's BIOS (BIOS: its file; ps2/ps2.BIN), and saving to a memory card.
#   tests/pcsx2.sh <name> <most seconds> [<seconds>:<button>|<seconds>:shot|<seconds>:quit ...]
# leaves build/test/pcsx2/<name>/{log.txt,sheet.png}, and the card's files in card/. CARD: such a folder to begin with;
# a copy is used, and without it the card is empty.
# BENCH: a folder with frames of an earlier test (its frames/): each is drawn again, and timed. No keys then.
# BIN: another test build, such as one a player's kit linked.
# CHECK=1: not the game, only its use of the card, one thing after another (console/ps2/card_check.h).
set -u
R=$(cd "$(dirname "$0")/.." && pwd); N=${1:?a name}; T=${2:?seconds}; shift 2
O=$R/build/test/pcsx2/$N; D=$O/PCSX2; H=$O/host/MEGPOID; BIOS=${BIOS:-$R/ps2/ps2.BIN}
[ -f "$BIOS" ] || { echo "pcsx2.sh: no BIOS at $BIOS"; exit 2; }
[ "$(sysctl -n kern.memorystatus_level)" -ge 40 ] || { echo "$N: not started, less than 40% of the memory is free"; exit 3; }
L=$R/build/test/3ds.lock; mkdir -p "$R/build/test"         # one emulator at a time, whichever
if [ -f "$L" ] && kill -0 "$(cat "$L")" 2>/dev/null; then echo "$N: not started, another test runs"; exit 3; fi
echo $$ > "$L"
[ -z "${CARD:-}" ] || CARD=$(cd "$CARD" && pwd) || exit 2
rm -rf "${O:?}.old"; [ ! -d "$O" ] || mv "$O" "$O.old"
mkdir -p "$H" "$D/inis" "$D/bios" "$D/memcards"
if [ -n "${CARD:-}" ]; then case $CARD in "$O"/*) CARD=$O.old${CARD#"$O"} ;; esac; cp -R "$CARD" "$D/memcards/card.ps2"; else python3 "$R/console/tools/card.py" "$D/memcards/card.ps2"; fi
rm -rf "${O:?}.old"; ln -s "$D/memcards/card.ps2" "$O/card"
for f in "${BIOS%.*}".*; do cp "$f" "$D/bios/"; done
E=$O/host/megpoid.elf; cp "${BIN:-$R/build/console/ps2/megpoid-script-mc.elf}" "$E"
[ -z "${BENCH:-}" ] || { touch "$H/bench"; cp -c "$BENCH"/frame*.bin "$H/"; }
[ -n "${BENCH:-}" ] || "$R/console/ps2/iso.sh" "$E" "${DISC:-$R/dist/3ds/3ds/Megpoid the Music#/disc}" "$O/t.iso" > "$O/iso.txt" || exit 1
cat > "$D/inis/PCSX2.ini" <<END
[UI]
SettingsVersion = 1
SetupWizardIncomplete = false
ConfirmShutdown = false
StartFullscreen = false
PauseOnFocusLoss = false
InhibitScreensaver = false
[AutoUpdater]
CheckAtStartup = false
[Folders]
Bios = bios
MemoryCards = memcards
[Filenames]
BIOS = $(basename "$BIOS")
[EmuCore]
HostFs = true
EnableFastBoot = true
EnableDiscordPresence = false
McdFolderAutoManage = false
[Framerate]
NominalScalar = ${SPEED:-4}
[EmuCore/GS]
Renderer = ${RENDERER:-13}
VsyncEnable = false
[MemoryCards]
Slot1_Enable = true
Slot1_Filename = card.ps2
Slot2_Enable = false
[SPU2/Output]
OutputMuted = true
[Logging]
EnableEEConsole = true
EnableIOPConsole = true
END
for a in "$@"; do
    case ${a#*:} in start) b=8;; select) b=1;; circle) b=2000;; cross) b=4000;; triangle) b=1000;; square) b=8000;; up) b=10;; down) b=40;; left) b=80;; right) b=20;; l) b=100;; r) b=200;; language) b=4;;
        shot) b=FFFFFFFF;; frame) b=FFFFFFFE;; quit) b=40000000;; x*) b=${a#*:x};; *) echo "what is $a?"; exit 2;; esac
    echo "${a%%:*} $b"
done > "$H/script.txt"
ISO=$O/t.iso; [ -z "${BENCH:-}" ] || ISO=
[ -z "${CHECK:-}" ] || touch "$O/host/check"
(cd "$O" && exec "$R"/build/toolchains/pcsx2/PCSX2-*.app/Contents/MacOS/PCSX2 -batch -nogui -datapath "$O" -logfile "$O/emulator.txt" -elf "$E" ${ISO:+"$ISO"} > "$O/out.txt" 2>&1) & P=$!; SECONDS=0
trap 'kill -9 "$P" 2>/dev/null' EXIT
python3 "$R/console/tools/guard.py" "$P" "${MOST:-6}" "$O/memory.log" & W=$!
while { [ -f "$H/log.txt" ] || [ $SECONDS -lt 25 ]; } && [ $SECONDS -lt "$T" ] && kill -0 "$P" 2>/dev/null && ! grep -q "threads [0-9]*$" "$H/log.txt" 2>/dev/null; do sleep 0.5; done
sleep 3; kill "$P" 2>/dev/null; sleep 1; kill -9 "$P" 2>/dev/null; wait $W 2>/dev/null       # the card is written a moment later
[ -f "$H/log.txt" ] && cp "$H/log.txt" "$O/log.txt" && tail -n "${LOG:-5}" "$O/log.txt" | cut -c1-250
[ -z "${CHECK:-}" ] || cat "$O/host/card.txt"
ls "$H"/shot*.bin >/dev/null 2>&1 && python3 "$R/console/tools/sheet.py" "$O/sheet.png" "${COLS:-3}" "${STEP:-2}" "$H"/shot*.bin
echo "$N: ${SECONDS} s"
rm -rf "${O:?}/frames"; mkdir "$O/frames"
for f in "$H"/frame*.bin "$H"/shot*.bin; do [ -f "$f" ] && { [ -n "${BENCH:-}" ] || [ -f "${f/shot/frame}" ] || [ -f "$O/frames/frame${f##*shot}" ]; } && mv "$f" "$O/frames/"; done
rm -f "${O:?}/t.iso" "${H:?}"/shot*.bin
