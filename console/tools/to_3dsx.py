#!/usr/bin/env python3
"""to_3dsx.py <elf, linked with its relocations left in> <smdh> <out.3dsx>: what devkitPro's 3dsxtool does, for a computer
that has none. The console loads the three parts wherever it likes, so with them goes a list of the words to change."""
import struct
import sys
from array import array
from pathlib import Path

BASE, PAGE = 0x100000, 0x1000
ABSOLUTE, RELATIVE = {2, 38}, {3, 41, 42, 107}      # R_ARM_ABS32, TARGET1; REL32, TARGET2, PREL31, TLS_IE32
IGNORED = {0, 28, 29, 30, 40, 10, 27, 43, 44, 47, 48, 102, 51, 104, 105, 106, 108}     # branches, which stay inside the code, and what is of a thread


def convert(elf, smdh):
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", elf)
    segments = [struct.unpack_from("<8I", elf, header[5] + header[9] * i) for i in range(header[10])]
    sections = [struct.unpack_from("<10I", elf, header[6] + header[11] * i) for i in range(header[12])]
    parts = [p for p in segments if p[0] == 1]
    assert len(parts) == 3 and parts[0][2] == BASE, "not linked with 3dsx.ld"
    # each part goes on where the one before ended, in whole pages
    starts, data, at = [], [], BASE
    for i, (_, offset, address, _, filled, size, _, _) in enumerate(parts):
        assert address == at, "a part of the program is not at its place"
        starts.append(address)
        data.append(bytearray(elf[offset:offset + filled] + bytes(-filled % 4 if i == 2 else 0)))
        at += (size + PAGE - 1) & -PAGE
    size = parts[2][5] + 3 & ~3
    which = lambda a: 2 if a >= starts[2] else 1 if a >= starts[1] else 0

    absolute, relative = [set(), set(), set()], [set(), set(), set()]
    for s in sections:
        if s[1] != 9 or not sections[s[7]][2] & 2:         # relocations, of what is loaded
            continue
        symbols, table = sections[s[6]][4], memoryview(elf)[s[4]:s[4] + s[5]]
        for where, info in struct.iter_unpack("<II", table):
            kind = info & 0xFF
            if kind in IGNORED:
                continue
            assert kind in ABSOLUTE or kind in RELATIVE, f"a relocation of kind {kind} at {where:08X}"
            symbol = struct.unpack_from("<IIIBBH", elf, symbols + 16 * (info >> 8))
            here = which(where)
            value, = struct.unpack_from("<I", data[here], where - starts[here])
            if kind in ABSOLUTE:
                if value:                   # nothing is there to point to
                    absolute[here].add(where)
            elif kind == 107 or which(symbol[1]) != here:       # of a thread's, it says where that is told, in the data
                relative[here].add((where, kind == 42, value))
    for here in range(3):
        for where in absolute[here]:
            value, = struct.unpack_from("<I", data[here], where - starts[here])
            assert BASE <= value <= starts[2] + size, f"{where:08X} points to nothing: {value:08X}"
            struct.pack_into("<I", data[here], where - starts[here], value - BASE)
        for where, short, value in relative[here]:
            to = (where + (value if not short else (value & 0x7FFFFFFF) - ((value & 0x40000000) << 1))) & 0xFFFFFFFF
            struct.pack_into("<I", data[here], where - starts[here], to - BASE | short << 28)

    def listed(places, start):
        out, at = array("H"), start
        for p in sorted(places):
            skip = (p - at) // 4
            if skip or not out:
                while skip > 0xFFFF:
                    out.extend((0xFFFF, 0))
                    skip -= 0xFFFF
                out.extend((skip, 0))
            if out[-1] == 0xFFFF:
                out.extend((0, 0))
            out[-1] += 1
            at = p + 4
        return out

    lists = [(listed(absolute[i], starts[i]), listed((w for w, *_ in relative[i]), starts[i])) for i in range(3)]
    if sys.byteorder == "big":
        [x.byteswap() for pair in lists for x in pair]
    out = b"".join([struct.pack("<II", len(a) // 2, len(r) // 2) for a, r in lists] + [bytes(d) for d in data] + [x.tobytes() for pair in lists for x in pair])
    out = struct.pack("<4sHHIIIIII", b"3DSX", 44, 8, 0, 0, len(data[0]), len(data[1]), size, size - len(data[2])) + b"%s" + out
    out, rest = out.split(b"%s", 1)
    end = len(out) + 12 + len(rest)
    end += -end % 4
    return (out + struct.pack("<III", end, len(smdh), 0) + rest).ljust(end, b"\0") + smdh


if __name__ == "__main__":
    Path(sys.argv[3]).write_bytes(convert(Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]).read_bytes()))
