#!/bin/bash
# psprecomp's headers with the consoles' own cpu.h and mem.h in place of its: build/console/include
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/console/include/psprecomp
for f in third_party/psprecomp/include/psprecomp/{hle,render,vfpu,dispatch,window,recomp_rt}.h console/rt/psprecomp/*.h; do
    cmp -s "$f" "build/console/include/psprecomp/$(basename "$f")" || cp "$f" build/console/include/psprecomp/
done
