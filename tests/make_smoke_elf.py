"""Write a tiny PSP module, with no game data, that exercises the whole pipeline.

It is laid out as Megpoid's executable is: linked at 0, .bss in a second segment. It keeps a
colour in .bss, fills the screen with it through sceDisplay and waits for vblanks forever.
"""
import struct
import sys

COLOUR = 0xFF2060C0          # 0xAABBGGRR
CODE, STUBS, INFO, LIB, NAME, NIDS = 0x0, 0x100, 0x200, 0x240, 0x260, 0x280
SEG, BSS, BSS_SIZE = 0x300, 0x1000, 0x100
A0, A1, A2, A3, T0, T1, T2 = 4, 5, 6, 7, 8, 9, 10


def i(op, rs, rt, imm): return op << 26 | rs << 21 | rt << 16 | imm & 0xFFFF
def lui(rt, v): return i(15, 0, rt, v)
def ori(rt, rs, v): return i(13, rs, rt, v)
def addiu(rt, rs, v): return i(9, rs, rt, v)
def lw(rt, o, rs): return i(35, rs, rt, o)
def sw(rt, o, rs): return i(43, rs, rt, o)
def bne(rs, rt, o): return i(5, rs, rt, o)
def j(a): return 2 << 26 | a >> 2
def jal(a): return 3 << 26 | a >> 2


code = [
    lui(T0, COLOUR >> 16), ori(T0, T0, COLOUR), sw(T0, BSS + 0x10, 0),
    lui(A0, 0x0400), addiu(A1, 0, 512), addiu(A2, 0, 3), jal(STUBS), addiu(A3, 0, 0),
]
loop = len(code) * 4
code += [
    lw(T0, BSS + 0x10, 0), lui(T1, 0x0400), lui(T2, 0x0409),
    sw(T0, 0, T1), addiu(T1, T1, 4), bne(T1, T2, -3 & 0xFFFF), 0,
    jal(STUBS + 8), 0, j(loop), 0,
]

seg = bytearray(SEG)
struct.pack_into(f"<{len(code)}I", seg, CODE, *code)
struct.pack_into("<4I", seg, STUBS, 0x03E00008, 0, 0x03E00008, 0)
struct.pack_into("<HBB28s5I", seg, INFO, 0, 1, 1, b"smoke", 0x8000, 0, 0, LIB, LIB + 20)
struct.pack_into("<IHHBBHII", seg, LIB, NAME, 0, 0, 5, 0, 2, NIDS, STUBS)
seg[NAME:NAME + 11] = b"sceDisplay\0"
struct.pack_into("<2I", seg, NIDS, 0x289D82FE, 0x984C27E7)   # SetFrameBuf, WaitVblankStart

names = b"\0.text\0.sceStub.text\0.rodata.sceModuleInfo\0.shstrtab\0"
SEG_OFF = 0x80
str_off = SEG_OFF + SEG
sh_off = str_off + len(names) + 3 & ~3


def sh(name, kind, addr, off, size):
    return struct.pack("<10I", names.index(name + b"\0"), kind, 0, addr, off, size, 0, 0, 4, 0)


sections = bytes(40) + sh(b".text", 1, CODE, SEG_OFF + CODE, len(code) * 4) \
    + sh(b".sceStub.text", 1, STUBS, SEG_OFF + STUBS, 16) \
    + sh(b".rodata.sceModuleInfo", 1, INFO, SEG_OFF + INFO, 0x34) \
    + sh(b".shstrtab", 3, 0, str_off, len(names))
elf = struct.pack("<16sHHIIIIIHHHHHH", b"\x7fELF\1\1\1", 0xFFA0, 8, 1, 0, 52, sh_off, 0, 52, 32, 2, 40, 5, 4)
elf += struct.pack("<8I", 1, SEG_OFF, 0, SEG_OFF + INFO, SEG, SEG, 5, 16)
elf += struct.pack("<8I", 1, SEG_OFF + SEG, BSS, 0, 0, BSS_SIZE, 6, 16)
elf = elf.ljust(SEG_OFF, b"\0") + seg + names
elf = elf.ljust(sh_off, b"\0") + sections
open(sys.argv[1], "wb").write(elf)
