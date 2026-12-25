#!/bin/bash
# The test bench (console/linux/main.c), to build in the Linux machine: build/console/arm/bench
set -eu
cd "$(dirname "$0")/../.."
O=${WORK:-$HOME/work}/bench; mkdir -p "$O"
CC=arm-linux-gnueabihf-gcc
console/headers.sh
P=third_party/psprecomp/src
[ "$O/game.o" -nt build/console/arm/game.s ] || (cd build/console/arm && $CC -c -marm -Wa,--keep-locals game.s -o "$O/game.o")
F="-O2 -g -marm -march=armv6k -mfpu=vfpv2 -mfloat-abi=hard -Wall -Wextra -Wno-unused-parameter -Ibuild/console/include -Iconsole/rt -Ibuild/console/arm -Isrc/host -D_GNU_SOURCE"
for f in console/arm/bridge.s console/rt/*.c console/linux/main.c $P/hle/{misc,display,utility,sysmem,iofilemgr,savedata,sync,intrman,power}.c $P/vfpu.c src/host/{firmware,sas}.c; do
    n=$O/$(basename "${f%.*}").o
    [ "$n" -nt "$f" ] && [ "$n" -nt console/rt/rt.h ] && [ "$n" -nt build/console/include/psprecomp/cpu.h ] || $CC $F -c "$f" -o "$n" &
done
wait
$CC -static -marm -Wl,--discard-none -o build/console/arm/bench "$O"/*.o -lm
