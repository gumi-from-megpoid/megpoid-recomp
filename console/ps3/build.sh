#!/bin/bash
# Builds Megpoid the Music# for PlayStation 3 (PSL1GHT) inside the Lima "megpoid" VM container.
# Output: build/console/ps3/megpoid.self (and EBOOT.BIN if fself is available).
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
O=$ROOT/build/console/ps3
mkdir -p "$O"

if command -v ppu-gcc >/dev/null 2>&1; then
    CC=ppu-gcc
    STRIP=ppu-strip
    FSELF=$(command -v make_self || command -v fself || true)
else
    # Run inside Lima megpoid VM using ps3dev/psl1ght container
    export PATH="/opt/homebrew/bin:$PATH"
    limactl shell --workdir "$ROOT" megpoid -- nerdctl run --rm -v "$ROOT:$ROOT" -w "$ROOT" \
        ps3dev/psl1ght bash console/ps3/build.sh
    exit $?
fi

echo "Building PS3 objects with $CC..."
PS3SDK=${PSL1GHT:-${PS3DEV:-/usr/local/ps3dev}/psl1ght}
CFLAGS="-O2 -Wall -Wextra -Wno-unused-parameter -DPS3 -DPSPRECOMP_REAL_THREADS=0 -I$ROOT/console/rt -I$ROOT/console/ps3 -I$ROOT/src/host -I$PS3SDK/ppu/include -I$ROOT/third_party/psprecomp/include"
OBJS=()
for f in console/ps3/*.c; do
    obj="$O/$(basename "${f%.c}").o"
    $CC $CFLAGS -c "$f" -o "$obj"
    OBJS+=("$obj")
done
$CC -o "$O/megpoid.elf" "${OBJS[@]}" -L"$PS3SDK/ppu/lib" -lrsx -lgcm_sys -laudio -lio -lnet -lnetctl -lsysutil -llv2 -lm
$STRIP "$O/megpoid.elf" -o "$O/megpoid.stripped.elf"
if [ -n "${FSELF:-}" ]; then
    "$FSELF" "$O/megpoid.stripped.elf" "$O/EBOOT.BIN"
    echo "PS3 EBOOT.BIN built: $O/EBOOT.BIN"
else
    cp "$O/megpoid.stripped.elf" "$O/EBOOT.BIN"
    echo "PS3 ELF built: $O/EBOOT.BIN"
fi
