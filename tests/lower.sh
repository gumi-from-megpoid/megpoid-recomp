#!/bin/bash
# The 3DS version's lower screen, without a 3DS: checks its touches and draws its pages into build/test/lower/sheet.png.
set -eu
cd "$(dirname "$0")/.."
console/tools/lower_art.sh
O=build/test/lower; mkdir -p "$O"
cc -O2 -g -Wall -Wextra -Wno-unused-const-variable -fsanitize=address,undefined -Ibuild/console/3ds/art -Iconsole/3ds -o "$O/lower_test" tests/lower_test.c console/3ds/lower.c console/3ds/lower_draw.c build/console/3ds/art/lower_art.c -lm
"$O/lower_test" "$O"
[ ! -x build/venv/bin/python3 ] || build/venv/bin/python3 -I - "$O" <<'P'
import sys, glob
from PIL import Image
for l in ("ja", "en"):
    f = sorted(glob.glob(sys.argv[1] + "/*-%s.ppm" % l))
    s = Image.new("RGB", (4 * 324, (len(f) + 3) // 4 * 244))
    for i, x in enumerate(f): s.paste(Image.open(x), (i % 4 * 324, i // 4 * 244))
    s.save(sys.argv[1] + "/sheet-%s.png" % l)
P
