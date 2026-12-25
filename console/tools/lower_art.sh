#!/bin/bash
# The letters and shapes of the 3DS version's lower screen: build/console/3ds/art/{lower_art.c,lower_sjis.h}
set -eu
cd "$(dirname "$0")/../.."
O=build/console/3ds/art; T=console/3ds; P=third_party/plutovg
[ "$O/lower_art.c" -nt console/tools/lower_art.c ] && [ "$O/lower_art.c" -nt $T/lower_text.h ] && [ "$O/lower_art.c" -nt $T/lower_chars.txt ] && [ "$O/lower_art.c" -nt src/art/logo.h ] && exit 0
mkdir -p "$O"
python3 -I - "$T/lower_chars.txt" "$O/lower_sjis.h" <<'P'
import sys
have = {}
for c in open(sys.argv[1], encoding="utf-8").read():
    if ord(c) > 126: have[int.from_bytes(c.encode("cp932"), "big")] = ord(c)
open(sys.argv[2], "w").write("#include <stdint.h>\n/* Shift JIS, Unicode */\nstatic const uint16_t SJIS[][2] = {\n" + "".join("    { 0x%04X, 0x%04X },\n" % p for p in sorted(have.items())) + "};\n")
P
cc -O2 -w -DPLUTOVG_BUILD -DPLUTOVG_BUILD_STATIC -I$P/include -I$P/source -o "$O/lower_art" console/tools/lower_art.c $P/source/*.c -lm
"$O/lower_art" assets/fonts $T/lower_text.h $T/lower_chars.txt "$O/lower_art.c"
