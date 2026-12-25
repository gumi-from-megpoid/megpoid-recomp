"""Where the PSP program has addresses in it, by the relocations of the file it came in: relocs(<EBOOT.elf>, program)."""
import struct

def relocs(path, p):
    """(words: the places of whole addresses; high: {place of a lui: its address' upper half as it is}; low: {place of the
    lower half: the whole address})"""
    d = open(path, "rb").read()
    at, = struct.unpack_from("<I", d, 32); n, = struct.unpack_from("<H", d, 48)
    ph, = struct.unpack_from("<I", d, 28)
    bases = [struct.unpack_from("<8I", d, ph + 32 * i)[2] for i in range(struct.unpack_from("<H", d, 44)[0])]
    words, high, low = [], {}, {}
    for s in (struct.unpack_from("<10I", d, at + 40 * i) for i in range(n)):
        if s[1] != 0x700000A0: continue
        waiting = {}                                    # register: its upper half
        for k in range(s[4], s[4] + s[5], 8):
            where, info = struct.unpack_from("<II", d, k)
            a, kind = where + bases[info >> 8 & 255] + 0x08804000, info & 255
            if a in p.other: continue                       # the one before it made the same half
            if kind == 2: words.append(a)
            elif kind == 5:
                x = p.at(a); assert x.op == "lui", hex(a)
                high[a] = x.imm >> 16; waiting[x.rt] = (x.imm, a)
            elif kind == 6:
                x = p.at(a)
                assert x.rs in waiting, "no upper half for %08X" % a
                low[a] = (waiting[x.rs][0] + x.imm & 0xFFFFFFFF) if x.op != "ori" else waiting[x.rs][0] | x.imm
            else: assert kind == 4, kind
    return words, high, low
