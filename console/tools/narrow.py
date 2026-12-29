#!/usr/bin/env python3
"""narrow.py <english.tsv> <out.tsv>: two words smaller, for a screen with less room at its edge than where letters are drawn finer."""
import os
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text(encoding="utf-8")
for key, word, size in (("450fbc266b16805e", "Select", 36), ("296c7e0a62fbdae8", "Change", 34)):
    was = f"{key}\t{word}\n"
    assert text.count(was) == 1, key
    text = text.replace(was, f"{key}\t{{{size}}}{word}\n")
os.makedirs(os.path.dirname(sys.argv[2]), exist_ok=True)
with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as out:
    out.write(text)
