"""The pictures a test build of the 3DS or the PS2 version wrote (shot*.bin), side by side in a PNG.
   sheet.py <out.png> <columns> <step> <shot.bin>...     step 2: every second pixel"""
import array, struct, sys, zlib


def png(path, w, h, rows):
    def part(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    raw = b''.join(b'\0' + r for r in rows)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(raw, 1)) + part(b'IEND', b''))


out, cols, step, pics = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), []
for name in sorted(sys.argv[4:]):
    with open(name, 'rb') as f: px = array.array('I', f.read())
    if len(px) == 480 * 272:                    # the PS2's are plain, and small
        pics.append([b''.join(v.to_bytes(4, 'little')[:3] for v in px[y * 480:y * 480 + 480]) for y in range(272)])
        continue
    if len(px) * 4 == 240 * 320 * 3:            # a 3DS's lower screen, its columns from below, blue first; as wide as the upper one
        b = px.tobytes()
        side = bytes(40 * 2 // step * 3)
        if step == 1: side = bytes(240)
        pics.append([side + b''.join(b[(x * 240 + 239 - y) * 3:(x * 240 + 240 - y) * 3][::-1] for y in [row * step // 2] for x in range(0, 320, 1)) + side if step == 2 else side + b''.join(b[(x * 240 + 239 - row // 2) * 3:(x * 240 + 240 - row // 2) * 3][::-1] * 2 for x in range(320)) + side for row in range(0, 480 // step)])
        continue
    # a 3DS's: the screen's columns are the rows here, each 512 long; or 256, in the coarser pictures
    row = {512 * 800: 512, 480 * 800: 480, 240 * 800: 240, 240 * 400: 240}.get(len(px), 256)      # on a real one exactly as many
    w, high = len(px) // row, 480 if row >= 480 else 240
    across = step if w == 800 else max(1, step // 2)
    pics.append([b''.join(bytes((v >> 24 & 255, v >> 16 & 255, v >> 8 & 255)) * (2 if w == 400 and step == 1 else 1) for v in px[high - 1 - y * high // 480:w * row:row * across]) for y in range(0, 480, step)])
if not pics: sys.exit('no pictures')
blank = [bytes(len(pics[0][0]))] * len(pics[0])
while len(pics) % cols: pics.append(blank)
rows = [b''.join(pics[i + c][y] for c in range(cols)) for i in range(0, len(pics), cols) for y in range(len(blank))]
png(out, len(rows[0]) // 3, len(rows), rows)
