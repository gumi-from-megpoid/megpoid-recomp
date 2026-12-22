#!/usr/bin/env python3
"""Add translations to src/text/english.tsv, which holds hashes instead of the game's Japanese.

    add_english.py <pairs.tsv>

A line of the pairs is <Japanese> TAB <English>, both with "\\n" for a line end and '#' for any
number. Run the game with MEGPOID_TEXT_LOG=<file> to have it write the strings it has no English
for. The pairs hold the game's text: keep them out of the repository.
"""
import re
import sys
from pathlib import Path

TABLE = Path(__file__).resolve().parent.parent / "src/text/english.tsv"


def key(japanese):
    """As translate() in src/host/text.c has it."""
    data = re.sub(r"[0-9]+", "#", re.sub(" +", " ", japanese)).lstrip(" ").rstrip(" \n\r").encode("cp932")
    h = 0xCBF29CE484222325
    for b in data:
        h = (h ^ b) * 0x100000001B3 & (1 << 64) - 1
    return f"{h:016x}"


def pieces(japanese, english):
    """The string itself, then the parts of it the game may draw one by one."""
    yield japanese, english
    a, b = japanese.split("\n"), english.split("\n")
    if len(a) == len(b) > 1:
        yield from zip(a, b)


def main():
    old = {}
    for line in TABLE.read_text(encoding="utf-8").splitlines() if TABLE.exists() else []:
        k, _, e = line.partition("\t")
        old[k] = e
    new, parts = {}, {}
    for line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines():
        japanese, _, english = line.partition("\t")
        if not english:
            continue
        for i, (j, e) in enumerate(pieces(japanese.replace("\\n", "\n"), english.replace("\\n", "\n"))):
            if j.strip() and e.strip():
                (parts if i else new).setdefault(key(j), e.replace("\n", "\\n"))
    table = {**parts, **old, **new}
    TABLE.parent.mkdir(exist_ok=True)
    TABLE.write_text("".join(f"{k}\t{e}\n" for k, e in sorted(table.items())), encoding="utf-8")
    print(f"{len(table)} translations, {len(table) - len(old)} of them new")


if __name__ == "__main__":
    main()
