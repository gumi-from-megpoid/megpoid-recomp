#!/bin/bash
# The 3DS version, in a machine with devkitARM (tools/3ds.sh runs it in a container): build/console/3ds/megpoid.3dsx
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
export PATH=$PATH:/opt/devkitpro/devkitARM/bin:/opt/devkitpro/tools/bin
O=${WORK:-build/console/3ds}/obj${SCRIPT:+-script}${HW:+-hw}${MORE:+-more}; OUT=build/console/3ds; mkdir -p "$O" "$OUT"
CC=arm-none-eabi-gcc CTR=/opt/devkitpro/libctru P=third_party/psprecomp/src
A="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
picasso -o "$O/shader.shbin" -h "$O/shader_shbin.h" console/3ds/shader.v.pica
(cd "$O" && printf '#include <stdint.h>\nextern const uint8_t shader_shbin[];\nextern const uint32_t shader_shbin_size;\n' > shader_shbin.h
 printf '\t.section .rodata\n\t.balign 4\n\t.globl shader_shbin, shader_shbin_size\nshader_shbin: .incbin "shader.shbin"\n1:\t.balign 4\nshader_shbin_size: .word 1b - shader_shbin\n' > data.s)
F="-O2 -g -mword-relocations -ffunction-sections -fomit-frame-pointer $A -Wall -Wextra -Wno-unused-parameter -Wno-format -D__3DS__ -DPSPRECOMP_REAL_THREADS=1 ${SCRIPT:+-DSCRIPT} ${TRACE:+-DTRACE} ${HW:+-DHARDWARE} ${MORE:-} -I$O -Ibuild/console/include -Iconsole/rt -Ibuild/console/arm -Isrc/host -I$OUT/art -Iconsole/3ds -Ibuild/console/english -I$CTR/include"
GAME=game.s
case "${MORE:-}" in *PROFILE*)              # the program notes where it is, at every label, and the times are taken of that (main.c)
    GAME=game-profile.s
    [ build/console/arm/$GAME -nt build/console/arm/game.s ] || sed 's/^\.L\(0[0-9A-F]*\):$/.L\1: P\1: str pc, [r10, #172]/' build/console/arm/game.s > build/console/arm/$GAME ;;
esac
[ "$O/game.o" -nt build/console/arm/$GAME ] || (set -e; G=$(cd "$O" && pwd)/game.o; cd build/console/arm && $CC $A -c $GAME -o "$G.new" && mv "$G.new" "$G") &
$CC $A -I"$O" -Wa,-I"$O" -c "$O/data.s" -o "$O/data.o"
$CC $A -c build/console/english/pictures.s -o "$O/pictures.o"
for f in console/arm/bridge.s console/rt/*.c console/3ds/*.c console/ps2/english.c $OUT/art/lower_art.c $P/hle/{misc,display,utility,sysmem,iofilemgr,savedata,sync,intrman,power}.c $P/vfpu.c src/host/{firmware,sas}.c; do
    n=$O/$(basename "${f%.*}").o
    { rm -f "$n"; E=; case $n in */iofilemgr.o) E="-DAHEAD -include console/3ds/ahead.h" ;; esac; $CC $F $E -c "$f" -o "$n"; } &
done
wait
for f in console/arm/bridge.s console/rt/*.c console/3ds/*.c; do n=$O/$(basename "${f%.*}").o; [ -f "$n" ] || { echo "$f was not compiled"; exit 1; }; done
[ -f "$O/game.o" ] || exit 1
$CC -specs=3dsx.specs -g $A -Wl,--gc-sections -Wl,-Map,"$O/map" -o "$OUT/megpoid.elf" "$O"/*.o -L$CTR/lib -lcitro3d -lctru -lm
V=${SCRIPT:+-script}; [ -z "${HW:-}" ] || V=-hw
smdhtool --create "Megpoid the Music#" "Megpoid the Music# for the 3DS, v$(cat VERSION)" "megpoid-recomp" build/icons/icon48.png "$OUT/megpoid.smdh"
3dsxtool "$OUT/megpoid.elf" "$OUT/megpoid$V.3dsx" --smdh="$OUT/megpoid.smdh"
if [ -n "${HW:-}" ] && { [ ! -f "$OUT/megpoid-link.3dsx" ] || [ console/3ds/link/agent.c -nt "$OUT/megpoid-link.3dsx" ] || [ console/3ds/link/chain.h -nt "$OUT/megpoid-link.3dsx" ]; }; then   # what the tests on a real console talk to
    $CC $A -O2 -Wall -Wextra -mword-relocations -D__3DS__ -I$CTR/include -specs=3dsx.specs console/3ds/link/agent.c -o "$O/link.elf" -L$CTR/lib -lctru -lm
    3dsxtool "$O/link.elf" "$OUT/megpoid-link.3dsx"
fi
ls -la "$OUT"/*.3dsx
[ -n "${KIT:-}" ] || exit 0
# For tools/kit_consoles.sh: all of it that has nothing of the game in it, to be linked on a player's computer.
K=$OUT/kit; rm -rf "$K"; mkdir -p "$K/obj" "$K/lib"
for o in "$O"/*.o; do case $(basename "$o") in game.o|vfpu_ops.o|pictures.o) ;; *) arm-none-eabi-strip --strip-debug -o "$K/obj/$(basename "$o")" "$o" ;; esac; done
for n in 3dsx_crt0.o crti.o crtbegin.o crtend.o crtn.o libgcc.a libc.a libm.a libsysbase.a; do cp "$($CC $A -print-file-name=$n)" "$K/lib/"; done
cp "$CTR/lib/libctru.a" "$CTR/lib/libcitro3d.a" "$K/lib/"
for l in "$K"/lib/*.a; do arm-none-eabi-strip --strip-debug "$l"; done
cp "$($CC $A -print-file-name=3dsx.ld)" "$K/"
cp "$OUT/megpoid.smdh" "$K/"
mkdir -p "$K/licenses"; cp -R /opt/devkitpro/licenses/. "$K/licenses/" 2>/dev/null || true
