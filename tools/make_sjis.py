#!/usr/bin/env python3
"""Write the table of Shift-JIS, as Microsoft's code page 932 has it, for src/port/port.c.

    make_sjis.py <sjis_table.h>
"""
import sys
from pathlib import Path

rows, codes = [], {}
for lead in range(0x81, 0xFD):
    row = []
    for trail in range(0x40, 0xFD):
        try:
            letter = bytes((lead, trail)).decode("cp932")
        except UnicodeDecodeError:
            letter = ""
        code = ord(letter) if len(letter) == 1 else 0
        if 0xA1 <= lead <= 0xDF:
            code = 0
        row.append(code)
        if code:
            codes.setdefault(code, []).append(lead << 8 | trail)
    rows.append(row)
out = ["static const uint16_t SJIS_ROWS[124][189] = {"]
out += ["    { " + ", ".join(map(str, r)) + " }," if any(r) else "    { 0 }," for r in rows]
out += ["};", "static const uint16_t SJIS_WRITTEN[][2] = {"]
out += [f"    {{ {c}, {int.from_bytes(chr(c).encode('cp932'), 'big')} }}," for c, many in sorted(codes.items()) if len(many) > 1]
out += ["};"]
path = Path(sys.argv[1])
path.parent.mkdir(parents=True, exist_ok=True)
path.write_text("\n".join(out) + "\n")
