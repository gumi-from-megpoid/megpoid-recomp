#!/usr/bin/env python3
"""Make every system's icons of appicon.jpg. Needs macOS, whose sips reads the picture.

    make_icons.py <appicon.jpg> <folder>
"""
import struct, subprocess, sys, tempfile, zlib
from pathlib import Path


def pixels(picture, side):
    """RGB rows, the picture's middle scaled to side by side."""
    with tempfile.TemporaryDirectory() as t:
        out = Path(t) / "i.bmp"
        subprocess.run(["sips", "-s", "format", "bmp", "-z", str(side), str(side), str(picture), "--out", str(out)], check=True, capture_output=True)
        d = out.read_bytes()
    at, w, h, bits = struct.unpack_from("<I", d, 10)[0], *struct.unpack_from("<ii", d, 18), struct.unpack_from("<H", d, 28)[0]
    step, pitch = bits // 8, (w * bits // 8 + 3) & ~3
    rows = []
    for y in range(abs(h)):
        o = at + (abs(h) - 1 - y if h > 0 else y) * pitch
        rows.append([(d[o + x * step + 2], d[o + x * step + 1], d[o + x * step]) for x in range(w)])
    return rows


def png(rows):
    alpha = len(rows[0][0]) == 4
    raw = b"".join(b"\0" + bytes(v for p in r for v in p) for r in rows)
    def chunk(kind, d):
        return struct.pack(">I", len(d)) + kind + d + struct.pack(">I", zlib.crc32(kind + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 6 if alpha else 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def rounded(rows, whole, corner):
    """On a clear square of `whole` pixels, its corners round, as macOS and Android draw icons."""
    n, edge = len(rows), (whole - len(rows)) // 2
    radius = n * corner
    out = [[(0, 0, 0, 0)] * whole for _ in range(whole)]
    for y in range(n):
        for x in range(n):
            dx = max(radius - x - 0.5, x + 0.5 - (n - radius), 0)
            dy = max(radius - y - 0.5, y + 0.5 - (n - radius), 0)
            far = (dx ** 2.5 + dy ** 2.5) ** 0.4 if dx and dy else max(dx, dy)
            out[y + edge][x + edge] = (*rows[y][x], round(255 * min(1, max(0, radius - far + 0.5))))
    return out


def tiles(rows, order):
    """RGB565 in the 3DS's order: 8 by 8 pixels at a time, and in those by Morton's curve."""
    out = bytearray()
    n = len(rows)
    for ty in range(0, n, 8):
        for tx in range(0, n, 8):
            for i in range(64):
                x = i & 1 | i >> 1 & 2 | i >> 2 & 4
                y = i >> 1 & 1 | i >> 2 & 2 | i >> 3 & 4
                r, g, b = rows[ty + y][tx + x]
                out += struct.pack("<H", r >> 3 << 11 | g >> 2 << 5 | b >> 3)
    return bytes(out)


def main():
    picture, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    (out / "icon.png").write_bytes(png(pixels(picture, 256)))
    with tempfile.TemporaryDirectory(suffix=".iconset") as t:
        for size in (16, 32, 128, 256, 512):
            for twice in (1, 2):
                n = size * twice
                name = f"icon_{size}x{size}{'@2x' if twice == 2 else ''}.png"
                (Path(t) / name).write_bytes(png(rounded(pixels(picture, round(n * 0.8047 / 2) * 2), n, 0.225)))
        subprocess.run(["iconutil", "-c", "icns", t, "-o", str(out / "megpoid.icns")], check=True)
    sizes = (16, 24, 32, 48, 64, 128, 256)
    parts = [png(pixels(picture, n)) for n in sizes]
    head, at = struct.pack("<HHH", 0, 1, len(sizes)), 6 + 16 * len(sizes)
    for n, p in zip(sizes, parts):
        head += struct.pack("<BBBBHHII", n & 255, n & 255, 0, 0, 1, 32, len(p), at)
        at += len(p)
    (out / "megpoid.ico").write_bytes(head + b"".join(parts))
    for name, n in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        folder = out / "android" / f"mipmap-{name}"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "ic_launcher.png").write_bytes(png(rounded(pixels(picture, n), n, 0.2)))
        whole = n * 108 // 48                   # an adaptive icon's layer, of which the middle is seen for certain
        (folder / "ic_front.png").write_bytes(png(pixels(picture, whole)))
    (out / "ios").mkdir(exist_ok=True)      # its corners are the system's work
    for name, n in (("60x60@2x", 120), ("60x60@3x", 180), ("76x76@2x~ipad", 152), ("83.5x83.5@2x~ipad", 167)):
        (out / "ios" / f"AppIcon{name}.png").write_bytes(png(pixels(picture, n)))
    (out / "icon48.png").write_bytes(png(pixels(picture, 48)))
    (out / "icon24.png").write_bytes(png(pixels(picture, 24)))
    (out / "icon24.tiles").write_bytes(tiles(pixels(picture, 24), None))
    (out / "icon48.tiles").write_bytes(tiles(pixels(picture, 48), None))
    print(out)


main()
