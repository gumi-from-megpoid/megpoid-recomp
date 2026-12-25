#!/bin/bash
# The PS2's disc: iso.sh <elf> <folder with the game's converted files, from console/tools/disc.sh> <out.iso>
set -eu
ELF=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); DISC=$(cd "$2" && pwd -P); OUT=$3
cd "$(dirname "$0")/../.."
T=$(mktemp -d "$PWD/build/console/ps2/iso.XXXXXX"); trap 'rm -rf "${T:?}"' EXIT
printf 'BOOT2 = cdrom0:\\MEGP_390.10;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n' > "$T/SYSTEM.CNF"
python3 console/tools/iso.py MEGP_390.10="$ELF" SYSTEM.CNF="$T/SYSTEM.CNF" PSP_GAME="$DISC/PSP_GAME" UMD_DATA.BIN="$DISC/UMD_DATA.BIN" "$OUT" MEGPOID
