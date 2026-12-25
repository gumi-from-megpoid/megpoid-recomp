#!/usr/bin/env python3
"""How evenly the icons of a song move over the screen, from what MEGPOID_ICONS wrote.

    notes.py <file> [pictures a second]

Each line is one icon in one picture: when it is seen, when it was drawn, the ticks the game placed it for and those
it is shown for, where the game had it, how far it was moved, and pixels to a tick. Gives, for the game's own
places and for those shown, how far from a steady movement an icon ever is, in pixels of the PSP's.
"""
import collections
import statistics
import sys


def off_line(points):
    """Largest and usual distance from the straight line through the points."""
    xs, ys = zip(*points)
    mx, my = statistics.fmean(xs), statistics.fmean(ys)
    slope = sum((x - mx) * (y - my) for x, y in points) / sum((x - mx) ** 2 for x in xs)
    rest = [y - my - slope * (x - mx) for x, y in points]
    return max(map(abs, rest)), statistics.pstdev(rest), slope


def main():
    icons, behind, seen, missed = collections.defaultdict(dict), [], {}, 0
    for line in open(sys.argv[1]):
        part = line.split()
        missed += part[:1] == ["missed"]
        if len(part) != 7:
            continue
        when, drawn, placed, tick, x, shift, per = map(float, part)
        if tick < 40:
            continue        # the music has not begun, and they stand, or it did 50 ms ago, and its clock is being set
        # The moment an icon is for tells which one it is, whatever picture it is in.
        icons[round((placed + (x - 90.5) / per) / 8)].setdefault(when, (x, x + shift))
        seen[when] = 1
        behind.append((tick - placed))
    rate = float(sys.argv[2]) if len(sys.argv) > 2 else 60
    game, shown, still, steps, used = [], [], 0, 0, 0
    for places in icons.values():
        track = sorted(places.items())
        if len(track) < rate * 0.7:
            continue
        used += 1
        game.append(off_line([(w, p[0]) for w, p in track]))
        shown.append(off_line([(w, p[1]) for w, p in track]))
        for (w0, a), (w1, b) in zip(track, track[1:]):
            steps += 1
            still += b[1] >= a[1]
    if not used:
        sys.exit("notes: no icon was seen long enough")
    gaps = [b - a for a, b in zip(sorted(seen), sorted(seen)[1:]) if b - a < 0.2]
    print(f"{used} icons, {steps} steps, pictures every {statistics.fmean(gaps) * 1e3:.2f} ms (+-{statistics.pstdev(gaps) * 1e3:.2f})")
    for name, of in ("the game's places", game), ("shown", shown):
        print(f"  {name:18} off a steady line at most {max(o[0] for o in of):.3f} px, usually {statistics.fmean(o[1] for o in of):.3f}, speed {statistics.fmean(o[2] for o in of):.2f} px/s")
    print(f"  behind what the game placed: {statistics.fmean(behind):.2f} ticks on average; steps standing still: {still}; drawn where the game had none: {missed}")
    if max(o[0] for o in shown) > 0.35 or still or missed:
        sys.exit("notes: not smooth")


main()
