#!/usr/bin/env python3
"""profile.py <profile.bin> <the build's elf> [lines]: where the game's program spent its time on a real 3DS.

For a build made with HW=1 MORE=-DPROFILE tools/3ds.sh, run by tests/3ds_hw.py. Functions by the PSP's addresses, then their hottest places."""
import array, re, struct, subprocess, sys
from bisect import bisect_right
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "console"))
from allegrex import Program

raw = open(sys.argv[1], "rb").read()
base, counts, most = struct.unpack("<I", raw[:4])[0], array.array("H", raw[4:]), int(sys.argv[3]) if len(sys.argv) > 3 else 30
symbols = subprocess.run(["nm", sys.argv[2]], capture_output=True, text=True, check=True).stdout
labels = sorted((int(a, 16), int(n, 16)) for a, n in re.findall(r"^([0-9a-f]+) \w P([0-9A-F]{8})$", symbols, re.M))
start = int(re.search(r"^([0-9a-f]+) \w game_text$", symbols, re.M)[1], 16)
p = Program(str(ROOT / "build/game/prepared.elf"))
calls = sorted({p.at(a).target for a in range(p.base, p.text_end, 4) if p.at(a).op == "jal"} | p.indirect)
at, total, functions, places = [a for a, n in labels], sum(counts), Counter(), Counter()
for i, c in enumerate(counts):
    if not c: continue
    n = labels[max(0, bisect_right(at, i * 8 + start - 8) - 1)][1]
    places[n] += c
    functions[calls[max(0, bisect_right(calls, n) - 1)]] += c
print(total, "looks")
for f, c in functions.most_common(most):
    print(f"{f:08X} {100 * c / total:5.1f}%  ", " ".join(f"{n:X}:{100 * k / total:.1f}" for n, k in places.most_common(400) if calls[max(0, bisect_right(calls, n) - 1)] == f)[:110])
