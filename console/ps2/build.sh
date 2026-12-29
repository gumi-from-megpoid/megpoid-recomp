#!/bin/bash
# The PS2 version: build/console/ps2/megpoid.elf. It needs ps2dev at build/toolchains/ps2dev, and the game made ready
# by console/to_ee.py. SCRIPT=1 a test build, TRACE=1 one that tells much, MC=1 with SCRIPT one that saves to the memory card and not to host:.
set -eu
cd "$(dirname "$0")/../.."
export PS2DEV=$PWD/build/toolchains/ps2dev/ps2dev; export PS2SDK=$PS2DEV/ps2sdk
export PATH=$PATH:$PS2DEV/ee/bin:$PS2DEV/iop/bin:$PS2DEV/dvp/bin
G=build/console/ee; O=build/console/ps2/obj${SCRIPT:+-script}${TRACE:+-trace}${MC:+-mc}; mkdir -p "$O"
CC=mips64r5900el-ps2-elf-gcc P=third_party/psprecomp/src
console/headers.sh
console/tools/pictures.sh
python3 console/tools/ps2_icon.py build/console/ps2
if [ ! -f $G/game.s ] || [ console/to_ee.py -nt $G/game.s ] || [ console/allegrex.py -nt $G/game.s ] || [ console/vfpu_runs.py -nt $G/game.s ] || [ build/game/prepared.elf -nt $G/game.s ]; then python3 console/to_ee.py build/game/prepared.elf build/game/EBOOT.elf $G; fi
[ build/console/ps2/game.o -nt $G/game.s ] || (cd $G && $CC -c game.s -o ../ps2/game.o)
python3 console/ps2/vu.py > "$O/draw.vsm" && dvp-as -o "$O/draw.o" "$O/draw.vsm"
python3 console/ps2/audio_first.py "$PS2SDK/iop/irx/audsrv.irx" "$O/audsrv.irx"
{ printf '\t.section .rodata\n'; for m in iomanX fileXio sio2man padman mcman mcserv cdfs libsd audsrv usbd bdm bdmfs_fatfs usbmass_bd; do
    I=$PS2SDK/iop/irx/$m.irx; [ $m != audsrv ] || I=$O/audsrv.irx
    printf '\t.balign 16\n\t.globl %s_irx, %s_irx_end\n%s_irx: .incbin "%s"\n%s_irx_end: .byte 0\n' $m $m $m "$I" $m; done; } > "$O/irx.s"
$CC -c "$O/irx.s" -o "$O/irx.o"
F="-O2 -g -G0 -D_EE -DPSPRECOMP_REAL_THREADS=1 -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -Wno-format -Wno-missing-field-initializers ${SCRIPT:+-DSCRIPT} ${TRACE:+-DTRACE} ${MC:+-DMC} ${PROFILE:+-DPROFILE=$PROFILE} ${SOUND:+-DSOUND=$SOUND} ${MORE:-} -Ibuild/console/include -Ibuild/console/english -Ibuild/console/ps2 -Iconsole/rt -I$G -Isrc/host -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$PS2SDK/ports/include -I$P/hle"
$CC -c console/ee/bridge.s -o "$O/bridge.o"
$CC -c build/console/english/pictures.s -o "$O/pictures.o"
# the pictures of the saves in its list are 1.2 MB, for more of them than the game makes: here a few will do
sed 's/^#define MAX_SLOTS .*/#define MAX_SLOTS 32/' $P/hle/savedata.c > "$O/savedata.c"
python3 console/direct_read.py $P/hle/iofilemgr.c "$O/iofilemgr.c"
PIDS=(); for f in console/rt/*.c console/ps2/*.c $P/hle/{misc,display,utility,sysmem,sync,intrman,power}.c $P/vfpu.c src/host/{firmware,sas}.c "$O/savedata.c" "$O/iofilemgr.c"; do
    $CC $F -c "$f" -o "$O/$(basename "${f%.*}").o" & PIDS+=($!)
done
for p in "${PIDS[@]}"; do wait "$p"; done
$CC -T console/ps2/linkfile -G0 -Wl,--gc-sections -Wl,--wrap=stat -Wl,--wrap=rename -Wl,--wrap=_fstat -Wl,--wrap=__smakebuf_r -Wl,-zmax-page-size=128 -Wl,-Map,"$O/map" -o "$O/megpoid.elf" "$O"/*.o build/console/ps2/game.o -L$PS2SDK/ee/lib -laudsrv -lfileXio -lpad -lmc -lcdvd -lpatches -lm -lcglue -lkernel
mips64r5900el-ps2-elf-readelf -lW "$O/megpoid.elf" | grep -E '^ +LOAD' | grep -qv '0x[0-9a-f]*0 0x[0-9a-f]*0 0x' && { echo "build.sh: a part of the program is not at a multiple of 16: the console would load it to the wrong place"; exit 1; }
OUT=build/console/ps2/megpoid${SCRIPT:+-script}${MC:+-mc}.elf
mips64r5900el-ps2-elf-strip "$O/megpoid.elf" -o "$OUT"
mips64r5900el-ps2-elf-size "$OUT"
