"""Make a decrypted module ready for the recompiler and the host's loader.

    python3 -I tools/prepare_elf.py <decrypted elf> <out elf>

Two things are done, both of which the PSP or its tools would have.

It is relocated to BASE, where a PSP loads a game. The executable is linked at 0 in two segments,
and what points into the second (.bss) holds offsets from that segment's start until a loader adds
it: 43,000 places in Megpoid, that is, every global variable. The relocation entries are kept,
moved along, as the recompiler finds functions through them.

It gets back the section names the recompiler looks for, which were blanked: ".text" for the code,
without which constants are read as code, and ".sceStub.text" for the firmware import thunks,
without which no firmware call is linked.
"""
import struct
import sys

BASE = 0x08804000
R_32, R_26, R_HI16, R_LO16 = 2, 4, 5, 6

d = bytearray(open(sys.argv[1], "rb").read())
if d[:4] != b"\x7fELF":
    sys.exit(f"{sys.argv[1]} is not a decrypted ELF")
entry, phoff, shoff = struct.unpack_from("<3I", d, 24)
phent, phnum, shent, shnum, shstr = struct.unpack_from("<5H", d, 42)
segs = [struct.unpack_from("<3I", d, phoff + i * phent) for i in range(phnum)]   # type, offset, vaddr
_, seg_off, seg_addr = segs[0]


def word(o):
    return struct.unpack_from("<I", d, o)[0]


def relocate(table, size):
    """Apply one section's entries. A HI16 needs the LO16 that follows it to know the carry."""
    rel = [struct.unpack_from("<IBBB", d, o) for o in range(table, table + size, 8)]
    high = []
    done = 0
    for n, (offset, kind, in_seg, to_seg) in enumerate(rel):
        at = segs[in_seg][1] + offset
        add = BASE + segs[to_seg][2]
        old = word(at)
        if kind == R_32:
            new = old + add
        elif kind == R_26:
            new = old & 0xFC000000 | ((old & 0x3FFFFFF) + (add >> 2)) & 0x3FFFFFF
        elif kind == R_HI16:
            high.append((at, add))
            continue
        elif kind == R_LO16:
            low = (old & 0xFFFF ^ 0x8000) - 0x8000
            for hi_at, hi_add in high:
                if hi_add != add:
                    sys.exit(f"relocation {n}: a HI16 and its LO16 name different segments")
                hi = word(hi_at)
                target = ((hi & 0xFFFF) << 16) + low + hi_add
                struct.pack_into("<I", d, hi_at, hi & 0xFFFF0000 | (target + 0x8000) >> 16 & 0xFFFF)
                done += 1
            high = []
            new = old & 0xFFFF0000 | (low + add) & 0xFFFF
        else:
            sys.exit(f"relocation {n}: type {kind} is not handled")
        struct.pack_into("<I", d, at, new & 0xFFFFFFFF)
        done += 1
    if high:
        sys.exit("a HI16 relocation has no LO16")
    for n, (offset, _, in_seg, _) in enumerate(rel):
        struct.pack_into("<I", d, table + n * 8, BASE + segs[in_seg][2] + offset)
    return done


count = 0
tables = [struct.unpack_from("<2I", d, shoff + i * shent + 16) for i in range(shnum)
          if word(shoff + i * shent + 4) == 0x700000A0]
if seg_addr == 0 and tables:                  # without them it only works where it is
    for table in tables:
        count += relocate(*table)
    for i in range(shnum):
        h = shoff + i * shent
        if struct.unpack_from("<I", d, h + 8)[0] & 2:                     # in memory
            struct.pack_into("<I", d, h + 12, word(h + 12) + BASE)
    for i in range(phnum):
        struct.pack_into("<I", d, phoff + i * phent + 8, segs[i][2] + BASE)
    struct.pack_into("<I", d, 24, entry + BASE)
    seg_addr = BASE

bias = seg_off - seg_addr
paddr = word(phoff + 12)
top, end = struct.unpack_from("<2I", d, (paddr & 0x7FFFFFFF) + 0x2C)

stubs = set()
while top < end:
    words, = struct.unpack_from("<B", d, top + bias + 8)
    stubs.add(struct.unpack_from("<I", d, top + bias + 16)[0])
    top += words * 4

str_hdr = shoff + shstr * shent
stab, slen = struct.unpack_from("<2I", d, str_hdr + 16)
names = bytearray(d[stab:stab + slen])
at = {n: len(names) + sum(len(m) + 1 for m in (b".text", b".sceStub.text")[:i])
      for i, n in enumerate((b".text", b".sceStub.text"))}
names += b".text\0.sceStub.text\0"
text = found = 0
for i in range(shnum):
    h = shoff + i * shent
    old, kind, flags, addr = struct.unpack_from("<4I", d, h)
    if kind != 1 or not flags & 4 or d[stab + old]:
        continue
    if addr in stubs:
        struct.pack_into("<I", d, h, at[b".sceStub.text"])
        found += 1
    elif not text:
        struct.pack_into("<I", d, h, at[b".text"])
        text = 1
struct.pack_into("<2I", d, str_hdr + 16, len(d), len(names))
d += names
open(sys.argv[2], "wb").write(d)
print(f"prepared: applied {count} relocations, named {text} code section and {found} of {len(stubs)} import sections")
