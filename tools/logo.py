#!/usr/bin/env python3
"""Draws the game's logo as shapes: src/art/logo.svg, for looking at, and src/art/logo.h, for the programs.

    tools/logo.py                 needs fontTools, for the small katakana

A unit is a quarter of a pixel of the game's own picture of 512 by 128; PLACE says where it lies in that.
A shape is corners "x y r", with what is rounded off at each; ";" begins another, and a hole goes round the
other way. After a change, run this and tests/lower.sh, and look at the title screen.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PLACE = (0.25, 109.7, 13.15)
BLACK, WHITE, ORANGE, GREY, GREEN = "000000", "ffffff", "e95513", "75716f", "0f7a38"
steps = []                       # kind, path, colour, colour, numbers


def corners(text):
    out = []
    for part in text.split(";"):
        v = [float(x) for x in part.split()]
        p = [tuple(v[i:i + 3]) for i in range(0, len(v), 3)]
        path = []
        for i, (x, y, r) in enumerate(p):
            ends = []
            a, b = p[i - 1], p[(i + 1) % len(p)]
            u = [((q[0] - x) / math.hypot(q[0] - x, q[1] - y), (q[1] - y) / math.hypot(q[0] - x, q[1] - y)) for q in (a, b)]
            angle = math.acos(max(-1, min(1, u[0][0] * u[1][0] + u[0][1] * u[1][1])))
            if r <= 0:
                path.append(("L", [(x, y)]))
                continue
            t = r / math.tan(angle / 2)
            k = 4 / 3 * math.tan((math.pi - angle) / 4) * r
            for d in u:
                ends += [(x + d[0] * t, y + d[1] * t), (x + d[0] * (t - k), y + d[1] * (t - k))]
            path += [("L", [ends[0]]), ("C", [ends[1], ends[3], ends[2]])]
        out += [("M", path[0][1])] + path[1:] + [("Z", [])]
    return out


def write(path):
    return "".join(c + " ".join(f"{round(x, 2):g} {round(y, 2):g}" for x, y in p) for c, p in path)


def text(string, size, x, base, squeeze=1.0):
    from fontTools.pens.recordingPen import DecomposingRecordingPen
    from fontTools.ttLib import TTFont
    font = TTFont(ROOT / "assets/fonts/MPLUSRounded1c-ExtraBold.ttf")
    glyphs, names, k = font.getGlyphSet(), font.getBestCmap(), size / font["head"].unitsPerEm
    out = []
    for ch in string:
        pen = DecomposingRecordingPen(glyphs)
        glyphs[names[ord(ch)]].draw(pen)
        at = lambda q: (x + q[0] * k * squeeze, base - q[1] * k)
        for op, a in pen.value:
            if op == "moveTo":
                now = a[0]
                out.append(("M", [at(now)]))
            elif op == "lineTo":
                now = a[0]
                out.append(("L", [at(now)]))
            elif op == "qCurveTo":
                a = list(a)
                if a[-1] is None:                       # a loop of nothing but what bends it
                    a[-1] = now = ((a[-2][0] + a[0][0]) / 2, (a[-2][1] + a[0][1]) / 2)
                    out.append(("M", [at(now)]))
                for i in range(len(a) - 1):
                    q = a[i]
                    e = a[i + 1] if i == len(a) - 2 else ((a[i][0] + a[i + 1][0]) / 2, (a[i][1] + a[i + 1][1]) / 2)
                    c = [tuple(s + 2 / 3 * (w - s) for s, w in zip(f, q)) for f in (now, e)]
                    out.append(("C", [at(c[0]), at(c[1]), at(e)]))
                    now = e
            else:
                out.append(("Z", []))
        x += glyphs[names[ord(ch)]].width * k * squeeze
    return out


def fill(p, colour): steps.append(("FILL", write(p), colour, colour, (0, 0, 0, 0)))
def around(p, colour, width, sharp=0): steps.append(("SHARP" if sharp else "ROUND", write(p), colour, colour, (width * 2, 0, 0, 0)))
def inside(p, colour, width): steps.append(("INSIDE", write(p), colour, colour, (width * 2, 0, 0, 0)))
def shade(p, top, bottom, a): steps.append(("SHADE", write(p), top, bottom, a))


def box(p):
    x, y = zip(*(q for _, ps in p for q in ps))
    return min(x), min(y), max(x), max(y)


# ---- the lines behind it, and the bar at their end
LINES = "10 282 0 1101 282 0 1101 388 0 290 388 0 290 380 0 1085 380 0 1085 290 0 10 290 0;" + ";".join(
    f"{x} {y} 0 1093 {y} 0 1093 {y + 8} 0 {x} {y + 8} 0" for x, y in ((70, 306), (142, 330), (210, 354)))
fill([(c, [(x + 4, y + 4) for x, y in p]) for c, p in corners(LINES)], WHITE)
fill(corners(LINES), BLACK)

# ---- megpoid
HOLE = "{0} 88 0 {0} 179 0 {1} 179 0 {1} 88 0"
LETTERS = [
    (1, "10 56 0 202 56 24 202 207 0 167 207 0 167 88 0 121 88 0 121 207 0 90 207 0 90 88 0 46 88 0 46 207 0 10 207 0"),
    (1, "222 56 25 362 56 25 362 149 0 253 149 0 253 176 0 330 176 0 330 151 0 362 151 0 362 207 25 222 207 25;"
        "253 88 0 253 116 0 330 116 0 330 88 0"),
    (1, "382 56 25 522 56 0 522 267 25 382 267 0 382 235 0 490 235 0 490 207 0 382 207 25;" + HOLE.format(418, 490)),
    (0, "546 56 0 682 56 25 682 207 25 578 207 0 578 263 0 546 263 0;" + HOLE.format(578, 650)),
    (0, "706 56 25 842 56 25 842 207 25 706 207 25;" + HOLE.format(738, 810)),
    (0, "863 7 0 901 7 0 901 44 0 863 44 0"),
    (0, "863 56 0 901 56 0 901 208 0 863 208 0"),
    (0, "922 56 25 1026 56 0 1026 8 0 1058 8 0 1058 207 0 922 207 25;" + HOLE.format(954, 1026)),
]
shapes = [(o, corners(s)) for o, s in LETTERS]
for _, p in shapes: around(p, BLACK, 8, 1)
for o, p in shapes:
    around(p, WHITE, 4, 1)
    if o:
        x0, y0, x1, y1 = box(p)
        shade(p, "f59f26", "e85505", (x0, y0, x0 + (x1 - x0) * .35, y1))
        inside(p, "a84a08", 3)
    else:
        fill(p, BLACK)

# ---- the small letters
for p in (text("アーティストボーカル", 32.5, -1, 36.5, 1.02), text("メグッポイド", 56, -2, 271, .985)):
    around(p, WHITE, 4)
    around(p, BLACK, .6)
    fill(p, BLACK)

# ---- the
the = [corners(s) for s in (
    "334 292 0 350 292 0 350 315 0 362 315 0 362 335 0 350 335 0 350 396 0 334 396 0",
    "390 292 0 406 292 0 406 315 0 450 315 16 450 379 0 434 379 0 434 327 5 406 327 0 406 379 0 390 379 0",
    "478 315 14 542 315 14 542 341 13 488 361 2 494 363 0 542 363 0 542 379 0 478 379 15;491 327 5 491 342.5 4 532 327.5 2")]
for p in the: around(p, BLACK, 8)
for p in the:
    around(p, WHITE, 4, 1 if p is not the[2] else 0)
    shade(p, "f59f1c", "ea5a04", (0, 292, 0, 392))
    inside(p, "a84a08", 3)

# ---- Music
EARS = "933 224 29 995 224 29 995 279 12 933 279 12;925 245 12 944 245 6 952 279 8 936 279 14;980 255 6 998 255 11 998 281 11 968 281 4"
music = [corners(s) for s in (
    "594 272 14 627.5 272 14 652 346 0 676.5 272 14 710 272 14 710 380 4 686 380 4 686 320 0 660 380 11.5 644 380 11.5 618 320 0 618 380 4 594 380 4",
    "738 308 4 758 308 4 758 376 10 794 376 10 794 308 4 814 308 4 814 394 23 738 394 23",
    "912 292 4 840 292 23.9 840 340 23.9 898 340 9.9 898 360 9.9 840 360 4 840 376 4 912 376 25 912 324 25 855 324 7.9 855 308 7.9 912 308 4",
    "954 288 4 970 288 4 970 402 18 931 402 16.9 931 368 16.9 954 368 0",
    "1066 276 4 1004 276 22 1004 362 22 1066 362 4 1066 344 4 1022 344 9 1022 294 9 1066 294 4")]
ears = corners(EARS)
around(ears, BLACK, 4)
for p in music: around(p, BLACK, 8)
fill(ears, WHITE)
fill(corners("938 230 24 988 230 24 988 261 0 993.5 261 5 993.5 273 5.5 936 273 6 931 253 4 938 252 2"), GREY)
fill(corners("944 237 17.9 982 237 17.9 982 262 0 944 262 0"), WHITE)
for r, colour in ((20, BLACK), (15, WHITE), (9.5, GREEN)):
    fill(corners(f"{962 - r} {260 - r} {r} {962 + r} {260 - r} {r} {962 + r} {260 + r} {r} {962 - r} {260 + r} {r}"), colour)
for p in music:
    around(p, WHITE, 4)
    fill(p, WHITE)
    inside(p, ORANGE, 4)

# ---- the sharp
sharp = corners("1129 76 1 1137 76 1 1086 327 1 1078 324 1;1150 73 1 1159 73 1 1106 336 1 1097 332 1;"
                "1096 160 0 1161 160 0 1157 184 0 1092 180 0;1084 224 0 1145 236 0 1140 260 0 1080 244 0")
around(sharp, BLACK, 8)
around(sharp, WHITE, 4)
shade(sharp, "c1141a", "e070ac", (1140, 76, 1090, 336))

# ---- out
k, dx, dy = PLACE
svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="-10 -3 1186 422"><title>Megpoid the Music♯</title>']
for n, (kind, path, a, b, v) in enumerate(steps):
    if kind == "FILL": svg.append(f'<path d="{path}" fill="#{a}"/>')
    elif kind == "SHADE":
        svg.append(f'<linearGradient id="g{n}" gradientUnits="userSpaceOnUse" x1="{v[0]:g}" y1="{v[1]:g}" x2="{v[2]:g}" y2="{v[3]:g}">'
                   f'<stop stop-color="#{a}"/><stop offset="1" stop-color="#{b}"/></linearGradient><path d="{path}" fill="url(#g{n})"/>')
    elif kind == "INSIDE":
        svg.append(f'<clipPath id="c{n}"><path d="{path}"/></clipPath><path d="{path}" clip-path="url(#c{n})" fill="none" stroke="#{a}" stroke-width="{v[0]:g}" stroke-miterlimit="10"/>')
    else:
        svg.append(f'<path d="{path}" fill="none" stroke="#{a}" stroke-width="{v[0]:g}" stroke-linejoin="{"round" if kind == "ROUND" else "miter"}" stroke-miterlimit="10"/>')
out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "src/art"
(out / "logo.svg").write_text("\n".join(svg + ["</svg>\n"]), encoding="utf-8")
bgr = lambda c: f"0xFF{c[4:6]}{c[2:4]}{c[0:2]}u".upper().replace("X", "x").replace("U", "u")
(out / "logo.h").write_text(
    "/* Made by tools/logo.py: the logo, from the back to the front. Colours are 0xAABBGGRR. */\n"
    "#ifndef MEGPOID_LOGO_H\n#define MEGPOID_LOGO_H\n#include <stdint.h>\n"
    f"#define LOGO_SCALE {k:g}\n#define LOGO_X {dx:g}\n#define LOGO_Y {dy:g}     /* in the game's picture */\n"
    "/* v is the width of a line, or where the shade begins and ends. */\n"
    "typedef struct { enum { LOGO_FILL, LOGO_ROUND, LOGO_SHARP, LOGO_INSIDE, LOGO_SHADE } kind; uint32_t colour, to; float v[4]; const char *path; } logo_step;\n"
    "static const logo_step LOGO[] = {\n"
    + "".join(f'    {{ LOGO_{kind}, {bgr(a)}, {bgr(b)}, {{ {", ".join(f"{x:g}" for x in v)} }},\n      "{path}" }},\n' for kind, path, a, b, v in steps)
    + "};\n#endif\n")
