#!/bin/bash
# The PS2's disc: iso.sh <elf> <folder with the game's converted files, from console/tools/disc.sh> <out.iso>
set -eu
ELF=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); DISC=$(cd "$2" && pwd -P); OUT=$3
cd "$(dirname "$0")/../.."
T=$(mktemp -d "$PWD/build/console/ps2/iso.XXXXXX"); trap 'rm -rf "${T:?}"' EXIT
printf 'BOOT2 = cdrom0:\\MEGP_390.10;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n' > "$T/SYSTEM.CNF"
# Create a PS2-only copy of PSP_GAME/USRDIR/DATA.ZIP with Online Play (_3) removed from the main menu.
cp -R "$DISC/PSP_GAME" "$T/PSP_GAME"
if [ -f "$T/PSP_GAME/USRDIR/DATA.ZIP" ]; then
    cc -O2 -o "$T/ps2_menu" console/tools/ps2_menu.c src/host/bimv.c
    mkdir -p "$T/patch/UI"
    unzip -q "$T/PSP_GAME/USRDIR/DATA.ZIP" "UI/0200_GAMEMENU.XAML.BIM" -d "$T/patch"
    "$T/ps2_menu" "$T/patch/UI/0200_GAMEMENU.XAML.BIM" "$T/patch/UI/0200_GAMEMENU.XAML.BIM.new"
    mv "$T/patch/UI/0200_GAMEMENU.XAML.BIM.new" "$T/patch/UI/0200_GAMEMENU.XAML.BIM"
    (cd "$T/patch" && zip -q -0 -u "$T/PSP_GAME/USRDIR/DATA.ZIP" "UI/0200_GAMEMENU.XAML.BIM")
fi
python3 console/tools/iso.py MEGP_390.10="$ELF" SYSTEM.CNF="$T/SYSTEM.CNF" PSP_GAME="$T/PSP_GAME" UMD_DATA.BIN="$DISC/UMD_DATA.BIN" "$OUT" MEGPOID
