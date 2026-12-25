"""For list.sh: how the names in the song list move from one frame to the next, and when the frames came.

    list.py <rows> <frames> <way>
"""
import statistics
import sys

SECONDS = 19.5      # at the end, in the list
FARTHEST = 32       # of the PSP's pixels in a frame: a row is 52
LATE = 0.030


def names(line):
    """Of the pieces of a frame, the names of the songs: their content, and where their middle is."""
    x0, y0, x1, y1 = map(float, line[3:7])
    tall = y1 - y0
    return line[2], y0 + tall / 2, abs(x0 - x1) < 0.5 and 165 < x0 < 470 and (abs(tall - 32) < 0.5 or abs(tall - 40) < 0.5), tall


frames = {}
for text in open(sys.argv[1]):
    line = text.split()
    if len(line) == 9:
        name, y, good, tall = names(line)
        # The hints for the buttons are as tall, but stand still at the top.
        if good:
            frames.setdefault(int(line[0]), {}).setdefault(name, []).append((y, line[7] == "1", float(line[8]) + tall / 2))
times = [float(t.split()[0]) for t in open(sys.argv[2]) if len(t.split()) == 5]
last = max(frames)
came = {last - i: t for i, t in enumerate(reversed(times))}
times = [t for t in times if t > times[-1] - SECONDS]
order = [f for f in sorted(frames) if f > last - len(times)]

far, wrong, steps, moving, still = [], 0, 0, 0, 0
for a, b in zip(order, order[1:]):
    # A name that is there once in both frames, and is not the same piece of the page's frame.
    here = {n: (frames[a][n][0][0], frames[b][n][0]) for n in frames[b] if n in frames[a] and len(frames[a][n]) == len(frames[b][n]) == 1}
    gone = [now[0] - was for was, now in here.values() if abs(now[0] - was) > 0.3]
    if len(gone) < 3:
        still += 1
        continue
    moving += 1
    by = statistics.median(gone)
    # The computer may stop the program for a moment: what it missed is made up for, and counted as late.
    if abs(by) > FARTHEST and came[b] - came[a] < 0.024:
        far.append((b - order[0], round(by)))
    for was, now in here.values():
        if abs(now[0] - was) > 0.3 and 20 < now[0] < 252:
            steps += 1
            wrong += not now[1] or abs(now[2] - was) > 5
late = sorted((round((y - x) * 1000) for x, y in zip(times, times[1:]) if y - x > LATE), reverse=True)
print(f"{len(times)} frames, the rows moving in {moving}; jumps {len(far)} {far[:6]}; names paired wrongly {wrong} of {steps}; late frames {len(late)} {late[:6]}")
sys.exit(not (moving > 200 and not far and wrong * 100 <= steps and len(late) <= 3))
