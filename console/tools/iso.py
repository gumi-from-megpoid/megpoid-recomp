#!/usr/bin/env python3
"""A PS2 disc image of a folder: iso.py <folder>, or <name>=<path>..., <out.iso> <label>. Plain ISO 9660, with the names as they are (upper
case, a point), files in the order of their names; the PS2's own reader wants no more. Files are read as they go."""
import os, struct, sys, time

SECTOR = 2048
both16 = lambda n: struct.pack("<H", n) + struct.pack(">H", n)
both32 = lambda n: struct.pack("<I", n) + struct.pack(">I", n)
T = time.gmtime()
STAMP = bytes([T.tm_year - 1900, T.tm_mon, T.tm_mday, 0, 0, 0, 0])
sectors = lambda n: (n + SECTOR - 1) // SECTOR

class Node:
    def __init__(self, path, name, parent):
        self.path, self.name, self.parent = path, name, parent or self
        self.dir = os.path.isdir(path)
        self.size = 0 if self.dir else os.path.getsize(path)
        self.kids = [Node(os.path.join(path, n), n, self) for n in sorted(os.listdir(path)) if not n.startswith(".")] if self.dir else []
        self.id = name.upper().encode() + (b"" if self.dir else b";1")
        self.at = 0

def record(ident, node):
    n = 33 + len(ident) + (len(ident) + 1) % 2
    return bytes([n, 0]) + both32(node.at) + both32(node.size) + STAMP + bytes([2 if node.dir else 0, 0, 0]) + both16(1) + bytes([len(ident)]) + ident + b"\0" * ((len(ident) + 1) % 2)

def listing(d):
    out = b""
    for r in [record(b"\0", d), record(b"\1", d.parent)] + [record(k.id, k) for k in sorted(d.kids, key=lambda k: k.id)]:
        if len(out) % SECTOR + len(r) > SECTOR: out += b"\0" * (SECTOR - len(out) % SECTOR)
        out += r
    return out + b"\0" * (-len(out) % SECTOR)

def tree(given):
    if len(given) == 1 and os.path.isdir(given[0]): return Node(given[0], "", None)
    root = Node(os.devnull, "", None)
    root.dir, root.id = True, b""
    root.kids = [Node(path, name, root) for name, path in sorted(g.split("=", 1) for g in given)]
    return root

def main(*given):
    *given, out, label = given
    root = tree(given)
    dirs, level = [], [root]
    while level: dirs += level; level = [k for d in level for k in d.kids if k.dir]
    files = [k for d in dirs for k in d.kids if not k.dir]
    files.sort(key=lambda f: (f.path.count(os.sep), f.path))
    for d in dirs: d.size = len(listing(d))
    def table(order):
        t = b""
        for d in dirs:
            i = d.id if d is not root else b"\0"
            t += bytes([len(i), 0]) + struct.pack(order + "IH", d.at, dirs.index(d.parent) + 1) + i + b"\0" * (len(i) % 2)
        return t
    size = len(table("<")); room = sectors(size)
    at = 18 + 2 * room
    for d in dirs: d.at = at; at += sectors(d.size)
    for f in files: f.at = at; at += sectors(f.size)
    text = lambda s, n: s.encode().ljust(n)
    stamp = time.strftime("%Y%m%d%H%M%S00", T).encode() + b"\0"
    head = (b"\1CD001\1\0" + text("PLAYSTATION", 32) + text(label, 32) + b"\0" * 8 + both32(at) + b"\0" * 32 + both16(1) + both16(1) + both16(SECTOR) + both32(size)
        + struct.pack("<II", 18, 0) + struct.pack(">II", 18 + room, 0) + record(b"\0", root) + text(label, 128) + text("", 128) + text("", 128) + text("PLAYSTATION", 128) + text("", 37 * 3)
        + stamp + stamp + b"0" * 16 + b"\0" + b"0" * 16 + b"\0" + b"\1\0")
    pad = lambda b: b + b"\0" * (-len(b) % SECTOR)
    with open(out, "wb") as o:
        o.write(b"\0" * SECTOR * 16); o.write(pad(head)); o.write(pad(b"\xffCD001\1"))
        o.write(pad(table("<"))); o.write(pad(table(">")))
        for d in dirs: assert o.tell() == d.at * SECTOR; o.write(listing(d))
        for f in files:
            assert o.tell() == f.at * SECTOR
            with open(f.path, "rb") as i:
                left = f.size
                while left:
                    b = i.read(min(left, 1 << 22)); left -= len(b)
                    if not b: raise SystemExit("%s became shorter" % f.path)
                    o.write(b)
            o.write(b"\0" * (-f.size % SECTOR))
    print("%s: %d files, %d MB" % (out, len(files), at * SECTOR >> 20))

if __name__ == "__main__": main(*sys.argv[1:])
