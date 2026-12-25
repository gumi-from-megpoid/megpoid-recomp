#!/usr/bin/env python3
"""nothing_of_the_game.py <folder>: fails if a file in it has anything of the game, its program or what was generated of it.

Pieces of 16 bytes are taken from all of the game's files, close together in its programs, and looked for at every place."""
import hashlib
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
# what came from elsewhere as it is, and cannot have anything of the game
OTHERS = ("kit/zig/", "kit/python/", "kit/ps2/bin/", "fonts/", "licenses/")

MOST = 400


def pieces(path, step):
    data = np.memmap(path, dtype=np.uint8, mode="r")
    at = np.arange(0, max(0, len(data) - 16), step)
    if not len(at):
        return np.empty((0, 2), np.uint64)
    block = np.stack([data[at + i] for i in range(16)], axis=1)
    varied = np.array([len(np.unique(b)) > 9 for b in block]) if len(block) < 400000 else (np.diff(np.sort(block, axis=1), axis=1) != 0).sum(axis=1) > 8
    return np.ascontiguousarray(block[varied]).view(np.uint64)


def main():
    folder = Path(sys.argv[1])
    game = [(p, 16 if p.suffix in (".elf", ".s", ".inc", ".bin") else 4096) for p in (
        ROOT / "build/game/EBOOT.elf", ROOT / "build/game/prepared.elf", ROOT / "build/console/english/pictures.s")]
    game += [(p, 2048) for p in (ROOT / "build/disc").rglob("*") if p.is_file() and p.stat().st_size > 64 and p.name != "PARAM.SFO"]
    known = np.concatenate([pieces(p, s) for p, s in game if p.exists()])
    if len(known) < 100000:
        sys.exit("nothing_of_the_game.py: the game's files are not in build/: nothing to compare with")
    whole = {(int(a), int(b)) for a, b in known}
    # a table of what a piece can begin with, to pass over nearly everything quickly
    odd, table = np.uint64(0x9E3779B97F4A7C15), np.zeros(1 << 24, bool)
    table[(known[:, 0] * odd) >> np.uint64(40)] = True
    hashes = {hashlib.sha256(p.read_bytes()).digest() for p, _ in game if p.exists()}
    bad = files = 0
    for path in sorted(folder.rglob("*")):
        name = path.relative_to(folder).as_posix()
        if path.is_symlink() or not path.is_file() or path.stat().st_size < 32 or any(o in name for o in OTHERS):
            continue
        files += 1
        raw = path.read_bytes()
        if hashlib.sha256(raw).digest() in hashes or name.endswith(("prepared.elf", "code.dylib", "code.so", "code.dll")) or "megpoid_funcs" in name:
            print("of the game:", name)
            bad += 1
            continue
        data, found = np.frombuffer(raw, np.uint8), set()
        for shift in range(8):
            words = data[shift:shift + (len(data) - shift) // 8 * 8].view(np.uint64)
            for i in np.flatnonzero(table[(words[:-1] * odd) >> np.uint64(40)]):
                pair = int(words[i]), int(words[i + 1])
                if pair in whole:
                    found.add(pair)
        # Tables of sound and picture formats, names of the console's functions and the like are in both.
        if len(found) > 30:
            print(f"{name}: {len(found)} pieces that are in the game, too")
        bad += len(found) > MOST
    print(f"{files} files looked through" + (", and there is something of the game" if bad else ": nothing of the game"))
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
