#!/usr/bin/env python3
"""Finish the C that psprecomp's recompiler writes, where it falls short of this game.

    fix_generated.py <prepared elf> <generated dir>

- Branches on the vector unit's conditions (bvt, bvf) are written as never taken.
- vcst, which loads a constant, is written as if it always were the first, 0. Turning an angle in radians into the
  vector unit's takes 2/pi: without it nothing the game places by angles is turned, such as the camera in GUMI's Room.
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
# Megpoid's text routines, the one that loads a song, the one that reads the songs of a saved game, and for
# stage.c the end of a frame, for unlock.c those of a load and a save; and the one that reads a tree, for page_load.c, and the one that
# waits for the keyboard to close, for osk.c; the main menu for home.c, the way to a song and the song for stage.c, and what places its icons for notes.c. The test module has none of them.
HOOKS = {
    0x08AEC824: "text_on_print", 0x08AEC984: "text_on_print", 0x08AEC718: "text_on_measure",
    0x08AEDC38: "text_on_clear", 0x08AEC24C: "text_on_destroy", 0x08AEE0B8: "text_on_upload", 0x08925D64: "text_on_pictured",
    0x0899A44C: "state_on_song", 0x089F1294: "mods_on_load", 0x08B146B8: "page_on_load",
    0x08AE9AA0: "stage_on_frame", 0x08810CB0: "unlock_on_load", 0x08812C30: "unlock_on_load",
    0x08A31BD4: "unlock_on_load", 0x08A31EF4: "unlock_on_save", 0x08A30908: "unlock_on_saved",
    0x08A31510: "osk_on_poll", 0x0887C8F8: "save_on_save", 0x0887C928: "save_on_load",
    0x0884F428: "list_on_load", 0x08AAE454: "list_on_page", 0x08A56E5C: "list_on_picture",
    0x08A37388: "session_on_open", 0x08A36110: "session_on_close", 0x08A36428: "session_on_create",
    0x08A36820: "session_on_find", 0x08A36B3C: "session_on_join", 0x08A36BDC: "session_on_leave",
    0x08A36804: "session_on_shut", 0x08A38F38: "session_on_update", 0x08ABC228: "session_on_dialog",
    0x08ABBFB0: "session_on_switch", 0x08ABABEC: "session_on_active", 0x08ABAC0C: "session_on_active",
    0x08ABACF8: "session_on_time", 0x08ABAF94: "session_on_me", 0x08ABAFD0: "session_on_host",
    0x08ABB00C: "session_on_there", 0x08ABB058: "session_on_here", 0x08ABB0A8: "session_on_count",
    0x08ABB0E4: "session_on_get", 0x08ABB284: "session_on_set", 0x08ABBD54: "session_on_quit",
    0x08ABBE28: "session_on_quality", 0x08ABBEF0: "session_on_worst", 0x08ABACC0: "session_on_entry",
    0x08A37094: "session_on_shared", 0x08A3981C: "session_on_user", 0x08A39838: "session_on_user_send",
    0x08A39898: "session_on_user_set", 0x08A39928: "session_on_user_clear", 0x08A39B20: "session_on_status",
    0x08A39B30: "session_on_status_mine", 0x08A39B84: "session_on_status_send", 0x08A39BC4: "session_on_status_seen",
    0x08A39C04: "session_on_live", 0x08A39C14: "session_on_live_mine", 0x08A39C28: "session_on_live_send",
    0x08A39C44: "session_on_score", 0x08A39C5C: "session_on_score_mine", 0x08A39C78: "session_on_score_send",
    0x08A3930C: "session_on_reset", 0x08A39370: "session_on_members", 0x08A393A0: "session_on_nth",
    0x088DA9F0: "session_on_row", 0x088DB2E4: "session_on_met", 0x088681AC: "session_on_ready",
    0x0899E898: "session_on_watch", 0x089A07E8: "session_on_panel_line", 0x089A0870: "session_on_panel_life",
    0x0888A7CC: "home_on_select", 0x0888A118: "stage_on_menu", 0x088BCDEC: "stage_on_list", 0x0899CF80: "stage_on_song",
    0x0899CA58: "stage_on_pause", 0x08A3A8CC: "stage_on_life", 0x08997AB4: "stage_on_lanes",
    0x08A3CF7C: "notes_on_layout", 0x08998808: "notes_on_place", 0x08998EDC: "notes_on_tail",
    0x08998A10: "notes_on_line",
}
CONSTANT = re.compile(r"(/\* ([0-9A-F]{8})  vcst .*\n *psp_vcst\(\d+, )0(, \d+\);)")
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


def split_register(path, most=2000):
    """One function of a hundred thousand calls takes a compiler many minutes, and many small ones seconds."""
    head, name, body = path.read_text().partition("void psp_recomp_register(void) {\n")
    calls = body.removesuffix("}\n").splitlines(keepends=True)
    if not name or len(calls) <= most or not all(c.startswith("    psp_register") for c in calls):
        return
    parts = [calls[i:i + most] for i in range(0, len(calls), most)]
    path.write_text(head + "".join(f"static void part_{i}(void) {{\n{''.join(p)}}}\n" for i, p in enumerate(parts))
                    + name + "".join(f"    part_{i}();\n" for i in range(len(parts))) + "}\n")


def main():
    elf, out = Elf(sys.argv[1]), Path(sys.argv[2])
    branches = conversions = constants = hooked = 0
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

    def constant(m):
        nonlocal constants
        address = int(m[2], 16)
        if address >= elf.code_end:
            return m[0]
        w = elf.word(address)
        if w >> 21 != 0x683:                         # VFPU4, vcst
            sys.exit(f"fix_generated: 0x{address:08X} is no vcst")
        constants += 1
        return f"{m[1]}{w >> 16 & 31}{m[3]}"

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
        fixed = START.sub(hook, TRAP.sub(trap, CONSTANT.sub(constant, text)))
        if fixed != path.read_text():
            path.write_text(fixed)

    split_register(out / "megpoid_register.c")

    header = out / "megpoid_funcs.h"
    text = header.read_text()
    if text.count(LOOP) != 1:
        sys.exit("fix_generated: the header has no PSP_LOOP to replace")
    header.write_text(text.replace(LOOP, '#  include "generated.h"\n'))
    if hooked not in (0, len(HOOKS)):
        sys.exit(f"fix_generated: {hooked} of {len(HOOKS)} routines to hook found: is this the game's version 1.04?")
    print(f"fixed {branches} vector branches, {conversions} conversions, {constants} constants, hooked {hooked} routines")
    if left:
        sys.exit("fix_generated: not handled:\n  " + "\n  ".join(left))


main()
