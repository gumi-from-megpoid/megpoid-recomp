#!/usr/bin/env python3
"""Turn the tables of src/text and src/art into C.

    make_tables.py <english.h> <art_table.h> <english.tsv> <pictures.tsv> <art.tsv>

A line of english.tsv, for src/host/text.c, is <key> TAB <English>. The key is the 16-digit hash of the
Japanese, so that none of the game's text is needed here; "\\n" ends a line and '#' takes the next number
of the Japanese. A leading "{26}" keeps the English within 26 pixels, for boxes that reach past the screen.

A line of pictures.tsv, for src/host/art.c, is <key> TAB <bytes> TAB <colours> TAB <English>: the hash of a
picture's data, its length, "-" for the picture's own colour or rrggbb/rrggbb for letters and their
outline, and what to write. "[left,right]" or "[left,right,top,bottom]" before a text confines it to that
part of the picture.

A line of art.tsv is <key> TAB <bytes> TAB <recipe>: see draw_recipe in src/host/art.c.
"""
import re
import sys
from pathlib import Path


def rows(name, columns):
    for number, line in enumerate(Path(name).read_text(encoding="utf-8").splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        cells = line.split("\t")
        if len(cells) != columns or not re.fullmatch("[0-9a-f]{16}", cells[0]) or not cells[-1]:
            sys.exit(f"{name}:{number}: not a line of this table")
        try:
            data = cells[-1].replace("\\n", "\n").encode("cp932")
        except UnicodeEncodeError as e:
            sys.exit(f"{name}:{number}: the game's font has no {e.object[e.start]!r}")
        yield int(cells[0], 16), cells[1:-1], '"' + "".join(f"\\{b:03o}" for b in data) + '"'


def bgr(rgb):
    return "0x" + rgb[4:6] + rgb[2:4] + rgb[0:2]


def write(name, text):
    out = Path(name)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text)


english, art, strings, pictures, drawings = sys.argv[1:]
write(english, "static const entry ENGLISH[] = {\n"
      + "".join(f"    {{ 0x{k:016X}u, {t} }},\n" for k, t in sorted({k: t for k, _, t in rows(strings, 2)}.items())) + "};\n")

labels = []
for key, (size, colours), text in rows(pictures, 4):
    fill, edge = (bgr(c) for c in colours.split("/")) if "/" in colours else (-1, -1)
    labels.append((int(size), key, f"    {{ 0x{key:016X}u, {size}, {fill}, {edge}, {text} }},\n"))
recipes = sorted((int(size), key, f"    {{ 0x{key:016X}u, {size}, {text} }},\n") for key, (size,), text in rows(drawings, 3))
sizes = sorted({r[0] for r in labels + recipes})
write(art, "static const uint32_t LENGTHS[] = { " + ", ".join(map(str, sizes)) + " };\n"
      + "static const label LABELS[] = {\n" + "".join(r[2] for r in sorted(labels))
      + "};\nstatic const drawing DRAWINGS[] = {\n" + "".join(r[2] for r in recipes) + "};\n")
