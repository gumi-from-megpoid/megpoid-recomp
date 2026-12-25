#!/bin/bash
# What tools/kit.sh puts in for the versions for the consoles: build/kits/consoles/3ds and ps2. All of the program but what
# is made of the game, already compiled, with the libraries it is linked to. It needs tools/toolchains.sh 3ds and ps2.
set -eu
cd "$(dirname "$0")/.."
K=build/kits/consoles
rm -rf "$K.new"; mkdir -p "$K.new/include/psprecomp" "$K.new/tools"
console/headers.sh
cp build/console/include/psprecomp/{cpu,mem,mem_fast,vfpu}.h "$K.new/include/psprecomp/"
cp console/rt/rt.h console/rt/vfpu_ops.c "$K.new/include/"
cp kit/c/{math,stdint,stdio,string}.h "$K.new/include/"
cp build/toolchains/ps2dev/ps2dev/ee/lib/gcc/mips64r5900el-ps2-elf/*/include/stddef.h "$K.new/include/"
cp console/{allegrex,imports,relocs,to_arm,to_ee,vfpu_runs}.py console/tools/iso.py console/tools/to_3dsx.py "$K.new/tools/"

python3 -I console/imports.py --names > "$K.new/tools/names.txt"

KIT=1 tools/3ds.sh | tail -1
mv build/console/3ds/kit "$K.new/3ds"
python3 -I console/3ds/for_lld.py "$K.new/3ds/3dsx.ld" "$K.new/3ds/3dsx.ld"
cp platform/3ds/README.txt "$K.new/3ds/"

console/ps2/build.sh > build/console/ps2/kit.log 2>&1 || { tail -20 build/console/ps2/kit.log; exit 1; }
B=build/toolchains/ps2dev/ps2dev/ee/bin/mips64r5900el-ps2-elf
P=$K.new/ps2; mkdir -p "$P/obj" "$P/lib"
for o in build/console/ps2/obj/*.o; do case $(basename "$o") in vfpu_ops.o|pictures.o) ;; *) $B-strip --strip-debug -o "$P/obj/$(basename "$o")" "$o" ;; esac; done
for n in crt0.o crti.o crtbegin.o crtend.o crtn.o libgcc.a libc.a libm.a libcdvd.a libpthread.a libpthreadglue.a libcglue.a libkernel.a; do cp "$($B-gcc -print-file-name=$n)" "$P/lib/"; done
for n in audsrv fileXio pad mc cdvd patches cglue kernel; do cp "build/toolchains/ps2dev/ps2dev/ps2sdk/ee/lib/lib$n.a" "$P/lib/"; done
for l in "$P"/lib/*.a; do $B-strip --strip-debug "$l"; done
cp console/ps2/linkfile platform/ps2/README.txt "$P/"
rm -rf "$K"; mv "$K.new" "$K"
du -sh "$K"/*
