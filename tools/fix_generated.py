#!/usr/bin/env python3
"""Finish the C that psprecomp's recompiler writes, where it falls short of this game.

    fix_generated.py <prepared elf> <generated dir>

- Branches on the vector unit's conditions (bvt, bvf) are written as never taken.
- floor.w.s, ceil.w.s and round.w.s are written as traps.
- The game's text routines ask src/host/text.c first, the loading of a song tells src/host/state.c, and
  that of a saved game's songs src/host/mods.c.
- PSP_LOOP and vcmov are pointed at the host's: see src/host/generated.h.

What is left unhandled in the game's code, other than its own `break` traps, is an error. Words past
the import stubs are data the recompiler took for code, and stay as they are.
"""
import re
import struct
import sys
from pathlib import Path

LOOP = "#  define PSP_LOOP(a)  ((void)0)\n"
UNHANDLED = "0 /* unhandled branch */"
BRANCH = re.compile(r"/\* ([0-9A-F]{8})  bv[tf]l? ")
TRAP = re.compile(r'psp_unimplemented\(0x([0-9A-F]{8})u, "([^"]*)"\);')
# Megpoid's text routines, the one that loads a song, and the one that reads the songs of a saved game. The test module has none of them.
HOOKS = {
    0x08AEC824: "text_on_print", 0x08AEC984: "text_on_print", 0x08AEC718: "text_on_measure",
    0x08AEDC38: "text_on_clear", 0x08AEC24C: "text_on_destroy", 0x08AEE0B8: "text_on_upload",
    0x0899A44C: "state_on_song", 0x089F1294: "mods_on_load",
}
START = re.compile(r"^(void psp_func_([0-9A-F]{8})\(void\) \{ )(psp_body_)", re.M)
ROUND = {12: "roundevenf", 14: "ceilf", 15: "floorf"}


class Elf:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        phoff, size, count = (struct.unpack_from(f, self.data, o)[0] for f, o in (("<I", 28), ("<H", 42), ("<H", 44)))
        self.segments = [struct.unpack_from("<8I", self.data, phoff + i * size) for i in range(count)]
        self.code_end = self.section(".sceStub.text")

    def section(self, wanted):
        shoff = struct.unpack_from("<I", self.data, 32)[0]
        size, count, names = struct.unpack_from("<3H", self.data, 46)
        sections = [struct.unpack_from("<10I", self.data, shoff + i * size) for i in range(count)]
        for s in sections:
            start = sections[names][4] + s[0]
            if self.data[start:self.data.index(b"\0", start)].decode() == wanted:
                return s[3]
        sys.exit(f"fix_generated: the ELF has no {wanted}")

    def word(self, address):
        for kind, offset, vaddr, _, filesz, *_ in self.segments:
            if kind == 1 and vaddr <= address < vaddr + filesz:
                return struct.unpack_from("<I", self.data, offset + address - vaddr)[0]
        sys.exit(f"fix_generated: no code at 0x{address:08X}")


def main():
    elf, out = Elf(sys.argv[1]), Path(sys.argv[2])
    branches = conversions = hooked = 0
    left = []

    def trap(m):
        nonlocal conversions
        address, name = int(m[1], 16), m[2]
        if address >= elf.code_end or name == "break":
            return m[0]
        w = elf.word(address)
        if w >> 21 == 0x230 and w & 63 in ROUND:     # COP1, single
            conversions += 1
            return f"psp_cpu.f[{w >> 6 & 31}] = fix_to_word({ROUND[w & 63]}(psp_cpu.f[{w >> 11 & 31}]));"
        left.append(f"0x{address:08X} {name}")
        return m[0]

    def hook(m):
        nonlocal hooked
        name = HOOKS.get(int(m[2], 16))
        if not name:
            return m[0]
        hooked += 1
        return f"{m[1]}if (!{name}()) {m[3]}"

    for path in sorted(out.glob("*.c")):
        lines = path.read_text().split("\n")
        at = None
        for i, line in enumerate(lines):
            if m := BRANCH.search(line):
                at = int(m[1], 16)
            elif UNHANDLED in line:
                w = elf.word(at)
                if w >> 21 != 0x248:                 # COP2, bc
                    sys.exit(f"fix_generated: 0x{at:08X} is no vector branch")
                taken = f"(psp_cpu.vfpu_cc >> {w >> 18 & 7} & 1) == {w >> 16 & 1}"
                lines[i] = line.replace(UNHANDLED, taken)
                branches += 1
        text = "\n".join(lines)
        fixed = START.sub(hook, TRAP.sub(trap, text))
        if fixed != path.read_text():
            path.write_text(fixed)

    header = out / "megpoid_funcs.h"
    text = header.read_text()
    if text.count(LOOP) != 1:
        sys.exit("fix_generated: the header has no PSP_LOOP to replace")
    header.write_text(text.replace(LOOP, '#  include "generated.h"\n'))
    if hooked not in (0, len(HOOKS)):
        sys.exit(f"fix_generated: {hooked} of {len(HOOKS)} routines to hook found: is this the game's version 1.04?")
    print(f"fixed {branches} vector branches, {conversions} conversions, hooked {hooked} routines")
    if left:
        sys.exit("fix_generated: not handled:\n  " + "\n  ".join(left))


main()
