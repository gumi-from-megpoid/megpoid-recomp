#!/usr/bin/env python3
"""Generates a 3D PlayStation 2 memory card icon of Gumi's head (gumi.ico + icon.sys)
and outputs build/console/ps2/gumi_icon.h plus a visual preview PNG (icon_preview.png).

PS2 .ico format (uncompressed, 16-bit A1B5G5R5 128x128 texture):
  - Header: magic (0x00010000), n_shapes (1), tex_type (7 = uncompressed 16-bit), 0, n_verts
  - Per vertex: n_shapes * (int16 x,y,z,w), normal (int16 x,y,z,w), uv (int16 u,v), rgba (uint8 r,g,b,a)
    All positions scaled by 4096.0 (1.0 = 4096), UVs scaled by 4096.0.
  - Animation header (20 bytes) + 1 frame with 1 key
  - 128x128 A1B5G5R5 texture (32768 bytes)
"""
import math
import os
import struct
import sys
import zlib

TEX_W, TEX_H = 128, 128


def rgba_to_abgr1555(r, g, b, a=255):
    r5 = max(0, min(31, int(r) >> 3))
    g5 = max(0, min(31, int(g) >> 3))
    b5 = max(0, min(31, int(b) >> 3))
    a1 = 1 if a >= 128 else 0
    return (a1 << 15) | (b5 << 10) | (g5 << 5) | r5


def make_gumi_texture():
    """Creates a 128x128 RGB texture atlas:
    - Top-left quadrant (0..63, 0..63): Face (peach skin, emerald eyes, eyelashes, blush, smile)
    - Top-right quadrant (64..127, 0..63): Hair (emerald green with subtle vertical strands & highlight band)
    - Bottom-left quadrant (0..63, 64..127): Goggles frame (warm orange-red) & white highlight
    - Bottom-right quadrant (64..127, 64..127): Goggles lens (dark glossy ruby-red with white reflection)
    """
    px = [[(120, 210, 95) for _ in range(TEX_W)] for _ in range(TEX_H)]

    for y in range(TEX_H):
        for x in range(TEX_W):
            if x < 64 and y < 64:
                # Face skin
                u = (x + 0.5) / 64.0
                v = (y + 0.5) / 64.0
                r, g, b = 252, 222, 200
                # Soft chin shading
                if v > 0.72:
                    t = (v - 0.72) / 0.28
                    r = int(r * (1.0 - 0.08 * t))
                    g = int(g * (1.0 - 0.10 * t))
                    b = int(b * (1.0 - 0.08 * t))
                # Blush cheeks
                for cx in (0.26, 0.74):
                    d = math.hypot((u - cx) * 1.1, (v - 0.60) * 1.8)
                    if d < 0.14:
                        k = (1.0 - d / 0.14) ** 2 * 0.55
                        r = int(r * (1 - k) + 255 * k)
                        g = int(g * (1 - k) + 145 * k)
                        b = int(b * (1 - k) + 145 * k)
                # Eyes (symmetric at u=0.32 and u=0.68, v=0.47)
                for cx in (0.31, 0.69):
                    dx = (u - cx) / 0.115
                    dy = (v - 0.48) / 0.145
                    dist = math.hypot(dx, dy)
                    if dist < 1.0:
                        # Eye white
                        r, g, b = 250, 250, 252
                        # Iris
                        if dist < 0.76:
                            if dy > 0.1:
                                r, g, b = 60, 220, 75
                            else:
                                r, g, b = 24, 130, 48
                            # Pupil
                            if dist < 0.36:
                                r, g, b = 18, 45, 22
                            # Specular highlight dots
                            if math.hypot(dx - 0.26, dy + 0.26) < 0.22:
                                r, g, b = 255, 255, 255
                            elif math.hypot(dx + 0.24, dy - 0.24) < 0.12:
                                r, g, b = 230, 255, 235
                    # Upper eyelash arch
                    if abs(dx) < 1.08 and -1.08 < dy < -0.58:
                        r, g, b = 38, 60, 32
                # Soft curved eyebrow (anti-aliased arc above eye)
                for cx in (0.31, 0.69):
                    ex = (u - cx) / 0.13
                    if abs(ex) < 1.0:
                        ey = v - (0.31 + 0.025 * ex * ex)
                        if abs(ey) < 0.018:
                            k = 1.0 - abs(ey) / 0.018
                            r = int(r * (1 - k) + 42 * k)
                            g = int(g * (1 - k) + 82 * k)
                            b = int(b * (1 - k) + 38 * k)
                # Cute smile (anti-aliased smooth arc)
                mx = (u - 0.50) / 0.12
                my = v - 0.73 - 0.040 * (1.0 - mx * mx)
                if abs(mx) < 1.0 and abs(my) < 0.026:
                    k = (1.0 - abs(my) / 0.026) * (1.0 - mx * mx * 0.6)
                    r = int(r * (1 - k) + 205 * k)
                    g = int(g * (1 - k) + 105 * k)
                    b = int(b * (1 - k) + 102 * k)
                # Soft nose dot
                nd = math.hypot(u - 0.50, v - 0.61)
                if nd < 0.020:
                    k = (1.0 - nd / 0.020) * 0.7
                    r = int(r * (1 - k) + 220 * k)
                    g = int(g * (1 - k) + 168 * k)
                    b = int(b * (1 - k) + 148 * k)
                px[y][x] = (r, g, b)

            elif x >= 64 and y < 64:
                # Emerald green hair with smooth subtle strands and anime highlight band
                u = (x - 64 + 0.5) / 64.0
                v = (y + 0.5) / 64.0
                strand = math.sin(u * math.pi * 10.0) * 0.5 + 0.5
                base = 0.94 + 0.06 * strand
                r = int(78 * base)
                g = int(208 * base)
                b = int(72 * base)
                # Darker tips at bottom
                if v > 0.72:
                    t = (v - 0.72) / 0.28
                    r = int(r * (1 - 0.22 * t))
                    g = int(g * (1 - 0.18 * t))
                    b = int(b * (1 - 0.15 * t))
                # Glossy highlight band
                if abs(v - 0.34) < 0.10:
                    k = (1.0 - abs(v - 0.34) / 0.10) ** 1.4 * 0.45
                    r = int(r * (1 - k) + 205 * k)
                    g = int(g * (1 - k) + 255 * k)
                    b = int(b * (1 - k) + 155 * k)
                px[y][x] = (r, g, b)

            elif x < 64 and y >= 64:
                # Goggle frame: orange-red metallic
                u = (x + 0.5) / 64.0
                v = (y - 64 + 0.5) / 64.0
                shade = 0.78 + 0.22 * math.sin(v * math.pi)
                px[y][x] = (int(238 * shade), int(86 * shade), int(38 * shade))

            else:
                # Goggle lens: dark glossy ruby-red with diagonal reflection streak
                u = (x - 64 + 0.5) / 64.0
                v = (y - 64 + 0.5) / 64.0
                r, g, b = 165, 28, 32
                if math.hypot(u - 0.5, v - 0.5) > 0.42:
                    r, g, b = 225, 76, 32
                # Specular streak
                s = (u + v) * 0.5
                if 0.30 < s < 0.44:
                    r, g, b = 255, 200, 190
                elif 0.50 < s < 0.56:
                    r, g, b = 240, 140, 130
                px[y][x] = (r, g, b)

    return px


def add_ellipsoid(tris, cx, cy, cz, rx, ry, rz, seg_u, seg_v, uv_box, chin_taper=0.0, front_only=False):
    u0, v0, u1, v1 = uv_box
    def pt(iu, iv):
        th = (iu / seg_u) * math.pi * 2.0
        ph = (iv / seg_v) * math.pi
        sp, cp = math.sin(ph), math.cos(ph)
        st, ct = math.sin(th), math.cos(th)
        taper = 1.0 - chin_taper * max(0.0, -cp)
        x = cx + rx * sp * st * taper
        y = cy + ry * cp
        z = cz + rz * sp * ct * taper
        nx, ny, nz = sp * st / rx, cp / ry, sp * ct / rz
        nl = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
        if front_only:
            # Map front hemisphere directly to face quadrant
            u = u0 + (u1 - u0) * (0.5 + 0.5 * sp * st)
            v = v0 + (v1 - v0) * (0.5 - 0.5 * cp)
        else:
            u = u0 + (u1 - u0) * (iu / seg_u)
            v = v0 + (v1 - v0) * (iv / seg_v)
        return (x, y, z), (nx / nl, ny / nl, nz / nl), (u, v)

    for iv in range(seg_v):
        for iu in range(seg_u):
            a = pt(iu, iv)
            b = pt(iu + 1, iv)
            c = pt(iu + 1, iv + 1)
            d = pt(iu, iv + 1)
            if front_only and (a[0][2] < cz - 0.01 and b[0][2] < cz - 0.01 and c[0][2] < cz - 0.01 and d[0][2] < cz - 0.01):
                continue
            tris.append((a, d, c))
            tris.append((a, c, b))


def build_gumi_head():
    tris = []
    # UV quadrants: face, hair, goggle frame, goggle lens
    UV_FACE = (0.02, 0.02, 0.48, 0.48)
    UV_HAIR = (0.52, 0.02, 0.98, 0.48)
    UV_FRAME = (0.02, 0.52, 0.48, 0.98)
    UV_LENS = (0.52, 0.52, 0.98, 0.98)

    # 1. Head / face (front hemisphere mapped directly to UV_FACE so eyes/smile sit centered on her face)
    add_ellipsoid(tris, 0.0, -0.02, 0.08, 1.00, 1.04, 0.94, 20, 14, UV_FACE, chin_taper=0.22, front_only=True)
    # Plain back of head (solid skin/hair underside)
    add_ellipsoid(tris, 0.0, -0.02, 0.0, 0.98, 1.02, 0.90, 12, 8, UV_HAIR, chin_taper=0.20)

    # 2. Hair dome / crown (shifted up & back so it never pokes through the face)
    add_ellipsoid(tris, 0.0, 0.24, -0.26, 1.18, 1.04, 1.02, 16, 10, UV_HAIR, chin_taper=0.04)

    # 3. Left & right bob hair side locks framing the face (flatter, layered, hugging cheeks)
    add_ellipsoid(tris, -0.94, -0.18, -0.02, 0.28, 0.92, 0.56, 10, 8, UV_HAIR, chin_taper=0.38)
    add_ellipsoid(tris,  0.94, -0.18, -0.02, 0.28, 0.92, 0.56, 10, 8, UV_HAIR, chin_taper=0.38)

    # 4. Back hair bob volume
    add_ellipsoid(tris, 0.0, -0.28, -0.58, 1.10, 0.90, 0.56, 12, 8, UV_HAIR, chin_taper=0.10)

    # 5. Front bangs (5 flatter overlapping locks tucked cleanly below goggles)
    for bx, by, bz, rx, ry, rz in [
        (-0.56, 0.48, 0.72, 0.26, 0.31, 0.13),
        (-0.28, 0.50, 0.84, 0.26, 0.32, 0.12),
        ( 0.00, 0.48, 0.87, 0.27, 0.34, 0.12),
        ( 0.28, 0.50, 0.84, 0.26, 0.32, 0.12),
        ( 0.56, 0.48, 0.72, 0.26, 0.31, 0.13),
    ]:
        add_ellipsoid(tris, bx, by, bz, rx, ry, rz, 6, 5, UV_HAIR, chin_taper=0.52)

    # 6. Signature orange-red forehead goggles (strap hugging hair dome + two frames + glossy lenses)
    add_ellipsoid(tris, 0.0, 0.92, -0.10, 1.10, 0.13, 0.96, 16, 5, UV_FRAME)
    for gx in (-0.40, 0.40):
        add_ellipsoid(tris, gx, 0.98, 0.78, 0.34, 0.27, 0.18, 12, 8, UV_FRAME)
        add_ellipsoid(tris, gx, 0.98, 0.90, 0.25, 0.19, 0.10, 10, 6, UV_LENS, front_only=True)

    return tris


def write_png(path, w, h, rgb_rows):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + bytes(c for px in row for c in px) for row in rgb_rows)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def render_preview(tris, tex, path, size=256):
    """Simple software z-buffer preview of the 3D Gumi head from front 3/4 view."""
    buf = [[(38, 52, 42) for _ in range(size)] for _ in range(size)]
    zbuf = [[-1e9 for _ in range(size)] for _ in range(size)]
    yaw, pitch = -0.25, 0.12
    cy, sy = math.cos(yaw), math.sin(yaw)
    cp, sp = math.cos(pitch), math.sin(pitch)
    lx, ly, lz = -0.4, 0.55, 0.72
    ll = math.sqrt(lx * lx + ly * ly + lz * lz)
    lx, ly, lz = lx / ll, ly / ll, lz / ll

    def xform(p, n):
        x, y, z = p
        rx = x * cy + z * sy
        rz = -x * sy + z * cy
        ry = y * cp - rz * sp
        rz2 = y * sp + rz * cp
        nx, ny, nz = n
        rnx = nx * cy + nz * sy
        rnz = -nx * sy + nz * cy
        rny = ny * cp - rnz * sp
        rnz2 = ny * sp + rnz * cp
        sx = (rx * 0.36 + 0.5) * size
        sy2 = (-ry * 0.36 + 0.52) * size
        return sx, sy2, rz2, (rnx, rny, rnz2)

    for a, b, c in tris:
        p0 = xform(a[0], a[1])
        p1 = xform(b[0], b[1])
        p2 = xform(c[0], c[1])
        minx = max(0, int(min(p0[0], p1[0], p2[0])))
        maxx = min(size - 1, int(max(p0[0], p1[0], p2[0])) + 1)
        miny = max(0, int(min(p0[1], p1[1], p2[1])))
        maxy = min(size - 1, int(max(p0[1], p1[1], p2[1])) + 1)
        denom = (p1[1] - p2[1]) * (p0[0] - p2[0]) + (p2[0] - p1[0]) * (p0[1] - p2[1])
        if abs(denom) < 1e-6:
            continue
        for y in range(miny, maxy + 1):
            for x in range(minx, maxx + 1):
                w0 = ((p1[1] - p2[1]) * (x - p2[0]) + (p2[0] - p1[0]) * (y - p2[1])) / denom
                w1 = ((p2[1] - p0[1]) * (x - p2[0]) + (p0[0] - p2[0]) * (y - p2[1])) / denom
                w2 = 1.0 - w0 - w1
                if w0 < 0 or w1 < 0 or w2 < 0:
                    continue
                z = w0 * p0[2] + w1 * p1[2] + w2 * p2[2]
                if z <= zbuf[y][x]:
                    continue
                zbuf[y][x] = z
                u = w0 * a[2][0] + w1 * b[2][0] + w2 * c[2][0]
                v = w0 * a[2][1] + w1 * b[2][1] + w2 * c[2][1]
                tx = max(0, min(TEX_W - 1, int(u * TEX_W)))
                ty = max(0, min(TEX_H - 1, int(v * TEX_H)))
                tr, tg, tb = tex[ty][tx]
                nx = w0 * p0[3][0] + w1 * p1[3][0] + w2 * p2[3][0]
                ny = w0 * p0[3][1] + w1 * p1[3][1] + w2 * p2[3][1]
                nz = w0 * p0[3][2] + w1 * p1[3][2] + w2 * p2[3][2]
                nl = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                diff = max(0.0, (nx * lx + ny * ly + nz * lz) / nl)
                shade = 0.52 + 0.48 * diff
                buf[y][x] = (min(255, int(tr * shade)), min(255, int(tg * shade)), min(255, int(tb * shade)))
    write_png(path, size, size, buf)


def build_ico(tris, tex):
    out = bytearray()
    n_verts = len(tris) * 3
    # Header: magic, n_shapes, tex_type (7 = 16-bit uncompressed), 0, n_verts
    out += struct.pack("<IIIII", 0x00010000, 1, 7, 0, n_verts)
    scale = 1100.0
    for tri in tris:
        for (px, py, pz), (nx, ny, nz), (u, v) in tri:
            # PS2 icon Y is down
            vx = int(max(-32767, min(32767, round(px * scale))))
            vy = int(max(-32767, min(32767, round(-py * scale))))
            vz = int(max(-32767, min(32767, round(pz * scale))))
            inx = int(max(-4096, min(4096, round(nx * 4096.0))))
            iny = int(max(-4096, min(4096, round(-ny * 4096.0))))
            inz = int(max(-4096, min(4096, round(nz * 4096.0))))
            iu = int(max(0, min(4096, round(u * 4096.0))))
            iv = int(max(0, min(4096, round(v * 4096.0))))
            out += struct.pack("<hhhh hhhh hh BBBB", vx, vy, vz, 0, inx, iny, inz, 0, iu, iv, 128, 128, 128, 128)
    # Animation header (20 bytes) + 1 frame (8 bytes + 1 key of 8 bytes)
    out += struct.pack("<IIfII", 0x01, 4, 1.0, 0, 1)
    out += struct.pack("<IIff", 0, 1, 0.0, 1.0)
    # 128x128 16-bit A1B5G5R5 texture
    for y in range(TEX_H):
        for x in range(TEX_W):
            r, g, b = tex[y][x]
            out += struct.pack("<H", rgba_to_abgr1555(r, g, b, 255))
    return bytes(out)


def build_icon_sys():
    """Creates a valid 964-byte PS2 icon.sys file referencing gumi.ico."""
    buf = bytearray(964)
    buf[0:4] = b"PS2D"
    struct.pack_into("<H", buf, 4, 0)
    struct.pack_into("<H", buf, 6, 36)  # line break offset in SJIS title
    struct.pack_into("<I", buf, 8, 0)
    struct.pack_into("<I", buf, 12, 0x60)  # background transparency
    # 4 corner background colors (RGBA uint32) - soft Gumi green gradient
    colors = [
        (36, 130, 56, 128),
        (24, 96, 46, 128),
        (16, 60, 32, 128),
        (28, 110, 50, 128),
    ]
    for i, c in enumerate(colors):
        struct.pack_into("<IIII", buf, 16 + i * 16, *c)
    # 3 light directions (XYZW float)
    lights = [
        (0.5, 0.5, 0.5, 0.0),
        (0.0, -0.4, -0.1, 0.0),
        (-0.5, -0.5, 0.5, 0.0),
    ]
    for i, l in enumerate(lights):
        struct.pack_into("<ffff", buf, 80 + i * 16, *l)
    # 3 light colors + ambient
    lcols = [
        (0.48, 0.48, 0.48, 0.0),
        (0.35, 0.35, 0.35, 0.0),
        (0.28, 0.28, 0.28, 0.0),
        (0.55, 0.55, 0.55, 0.0),
    ]
    for i, c in enumerate(lcols):
        struct.pack_into("<ffff", buf, 128 + i * 16, *c)
    # Title in Shift-JIS (68 bytes at offset 192)
    title = "Megpoid the Music#".encode("shift_jis")
    buf[192:192 + len(title)] = title
    # Icon filenames (64 bytes each at 260, 324, 388)
    for off in (260, 324, 388):
        buf[off:off + 8] = b"gumi.ico"
    return bytes(buf)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "build/console/ps2"
    os.makedirs(out_dir, exist_ok=True)
    tex = make_gumi_texture()
    tris = build_gumi_head()
    ico = build_ico(tris, tex)
    sys_bin = build_icon_sys()

    preview = os.path.join(out_dir, "icon_preview.png")
    render_preview(tris, tex, preview)

    hdr = os.path.join(out_dir, "gumi_icon.h")
    with open(hdr, "w") as f:
        f.write("/* Generated by console/tools/ps2_icon.py: PS2 memory card Gumi head icon. */\n")
        f.write("#ifndef MEGPOID_GUMI_ICON_H\n#define MEGPOID_GUMI_ICON_H\n#include <stdint.h>\n")
        for name, data in [("PS2_ICON_SYS", sys_bin), ("PS2_GUMI_ICO", ico)]:
            f.write(f"static const unsigned {name}_SIZE = {len(data)}u;\n")
            f.write(f"static const uint8_t {name}[{len(data)}] = {{\n")
            for i in range(0, len(data), 16):
                f.write("    " + ",".join(f"0x{b:02X}" for b in data[i:i + 16]) + ",\n")
            f.write("};\n")
        f.write("#endif\n")
    print(f"ps2_icon: {len(tris)} tris, icon.sys {len(sys_bin)} B, gumi.ico {len(ico)} B -> {hdr}, {preview}")


if __name__ == "__main__":
    main()
