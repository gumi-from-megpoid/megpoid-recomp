#!/bin/bash
# The 3DS version: build/console/3ds/megpoid.3dsx, by the devkitPro container in the Lima machine "megpoid"
# (tools/toolchains.sh makes that). SCRIPT=1: a test version (HW=1: one for a real console, tests/3ds_hw.py), which reads its buttons from a file and logs its speed.
set -eu
cd "$(dirname "$0")/.."
GAME=build/game/prepared.elf
[ -f "$GAME" ] || { echo "3ds.sh: build the game for this computer first (tools/build.sh)"; exit 1; }
[ build/console/arm/game.s -nt console/to_arm.py ] && [ build/console/arm/game.s -nt "$GAME" ] && [ build/console/arm/game.s -nt console/allegrex.py ] && [ build/console/arm/game.s -nt console/vfpu_runs.py ] || python3 -I console/to_arm.py "$GAME" build/console/arm
console/headers.sh
mkdir -p build/console/3ds
console/tools/lower_art.sh
console/tools/pictures.sh
[ "$(limactl list -f "{{.Status}}" megpoid)" = Running ] || {   # it answers long before "start" returns
    nohup limactl start --tty=false megpoid > /dev/null 2>&1 &
    for i in $(seq 60); do sleep 2; limactl shell --workdir / megpoid -- bash -c "test -f '$PWD/README.md' && nerdctl info" >/dev/null 2>&1 && break; done
}
limactl shell --workdir / megpoid -- bash -c "mkdir -p ~/work/3ds; nerdctl run --rm -e SCRIPT=${SCRIPT:-${HW:-}} -e HW=${HW:-} -e MORE=${MORE:-} -e TRACE=${TRACE:-} -e KIT=${KIT:-} -e WORK=/obj -v ~/work/3ds:/obj -v '$PWD:$PWD' devkitpro/devkitarm '$PWD/console/3ds/build.sh'"
