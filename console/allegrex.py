"""The PSP program as the translators see it: decoded instructions, labels and the data around them."""
import struct
from collections import namedtuple

REG = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split()
ZERO, AT, V0, V1, A0, SP, RA = 0, 1, 2, 3, 4, 29, 31

# op, registers by role, immediate, branch target
Ins = namedtuple("Ins", "op rs rt rd sa imm target word")

SPECIAL = {0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 10: "movz", 11: "movn", 12: "syscall", 13: "break", 15: "sync",
           16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo", 22: "clz", 23: "clo", 24: "mult", 25: "multu", 26: "div", 27: "divu", 28: "madd", 29: "maddu",
           32: "addu", 33: "addu", 34: "subu", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor", 42: "slt", 43: "sltu", 44: "max", 45: "min", 46: "msub", 47: "msubu"}
REGIMM = {0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl", 16: "bltzal", 17: "bgezal"}
MAIN = {4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 8: "addiu", 9: "addiu", 10: "slti", 11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 15: "lui",
        20: "beql", 21: "bnel", 22: "blezl", 23: "bgtzl", 32: "lb", 33: "lh", 34: "lwl", 35: "lw", 36: "lbu", 37: "lhu", 38: "lwr", 40: "sb", 41: "sh", 42: "swl", 43: "sw",
        46: "swr", 47: "cache", 48: "ll", 49: "lwc1", 56: "sc", 57: "swc1"}
FPU = {0: "add.s", 1: "sub.s", 2: "mul.s", 3: "div.s", 4: "sqrt.s", 5: "abs.s", 6: "mov.s", 7: "neg.s", 12: "round.w.s", 13: "trunc.w.s", 14: "ceil.w.s", 15: "floor.w.s", 36: "cvt.w.s"}
BRANCHES = set("beq bne blez bgtz bltz bgez beql bnel blezl bgtzl bltzl bgezl bc1f bc1t bc1fl bc1tl bvf bvt bvfl bvtl bltzal bgezal".split())
LOADS = {"lb": 1, "lbu": 1, "lh": 2, "lhu": 2, "lw": 4, "ll": 4}
STORES = {"sb": 1, "sh": 2, "sw": 4, "sc": 4}

def decode(w, pc):
    o, rs, rt, rd, sa, f = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w & 63
    imm = w & 0xFFFF
    simm = imm - 0x10000 if imm & 0x8000 else imm
    near = (pc + 4 + (simm << 2)) & 0xFFFFFFFF
    I = lambda op, imm=0, target=0: Ins(op, rs, rt, rd, sa, imm, target, w)
    if w == 0: return I("nop")
    if o == 0:
        op = SPECIAL.get(f)
        if f == 2 and rs == 1: op = "rotr"
        if f == 6 and sa == 1: op = "rotrv"
        if f == 13: return I("break", w >> 6 & 0xFFFFF)
        return I(op or "?")
    if o == 1: return I(REGIMM.get(rt, "?"), 0, near)
    if o in (2, 3): return I("j" if o == 2 else "jal", 0, (pc + 4 & 0xF0000000) | (w & 0x3FFFFFF) << 2)
    if o == 17:
        if rs == 0: return I("mfc1")
        if rs == 4: return I("mtc1")
        if rs == 2: return I("cfc1")
        if rs == 6: return I("ctc1")
        if rs == 8 and rt < 4: return I(("bc1f", "bc1t", "bc1fl", "bc1tl")[rt], 0, near)
        if rs == 16: return I(FPU.get(f) or ("c.cond" if f >= 48 else "?"), f & 15)       # fs is rd, ft is rt, fd is sa
        if rs == 20 and f == 32: return I("cvt.s.w")
        return I("?")
    if o == 18:
        if rs == 8 and rt < 4: return I(("bvf", "bvt", "bvfl", "bvtl")[rt], 0, near)
        if rs == 3: return I("mfv", w & 0xFF)
        if rs == 7: return I("mtv", w & 0xFF)
        return I("?")
    if o == 28:
        if f == 0x24: return I("mfic")
        if f == 0x26: return I("mtic")
        return I("?")
    if o == 31:
        if f == 0: return I("ext")                  # position sa, size rd + 1
        if f == 4: return I("ins")                  # position sa, last bit rd
        if f == 32: return I({2: "wsbh", 3: "wsbw", 16: "seb", 20: "bitrev", 24: "seh"}.get(sa, "?"))
        return I("?")
    if o in (24, 25, 27, 52, 53, 54, 55, 60): return I("vfpu" if o != 54 else "lv.q", simm)
    if o in (50, 58): return I("lv.s" if o == 50 else "sv.s", simm & ~3)
    if o == 62: return I("sv.q", simm & ~3)
    if o == 63: return I("vfpu")
    op = MAIN.get(o)
    if op in ("andi", "ori", "xori"): return I(op, imm)
    if op == "lui": return I(op, imm << 16)
    if op in BRANCHES: return I(op, 0, near)
    return I(op or "?", simm)

class Program:
    def __init__(self, path, text_end=0x08C3F928):
        d = open(path, "rb").read()
        self.offset, self.base = struct.unpack_from("<II", d, 56)
        self.size, self.memory = struct.unpack_from("<II", d, 68)
        self.d, self.text_end = d, text_end
        at, = struct.unpack_from("<I", d, 32); n, = struct.unpack_from("<H", d, 48)
        for s in (struct.unpack_from("<10I", d, at + 40 * i) for i in range(n)):
            if s[1] == 8: self.memory = max(self.memory, s[3] + s[5] - self.base)       # what starts as zeros
        self.entry, = struct.unpack_from("<I", d, 24)
        self.ins = [decode(self.word(a), a) for a in range(self.base, text_end, 4)]
        # sceGuStart writes its list past the cache, by an address with this bit; here it is read by the same processor.
        at = (0x08B3289C - self.base) >> 2
        assert self.ins[at].op == "lui" and self.ins[at].imm == 0x40000000
        self.ins[at] = self.ins[at]._replace(imm=0)
        # The movies' player shows a picture before the first is made, if that takes long, and by a number of the buffer
        # that nobody has set: what was in memory before leads anywhere. Where it sets its other numbers to 0 it sets
        # $a0 to the same address twice; the second time it sets that number to 0 instead.
        at = (0x08B03FE4 - self.base) >> 2
        assert self.ins[at] == self.ins[at - 2] and self.ins[at].op == "lui" and self.ins[at + 3].op == "sw" and self.ins[at + 3].imm == 24
        self.ins[at] = self.ins[at + 3]._replace(imm=76)
        self.other = {self.base + at * 4}               # no longer what the file's relocations say
        # One function takes 4 bytes of the stack. The PS2 puts a thread's registers there when another one's turn comes, some
        # of them 64 bits wide, and stops at an address that is not of 8: whenever its timer came in just there.
        odd = [i for i, x in enumerate(self.ins) if x.op == "addiu" and x.rs == x.rt == 29 and x.imm & 15]
        assert [(self.base + i * 4, self.ins[i].imm) for i in odd] == [(0x08B234E0, -4), (0x08B23510, 4)]
        for i in odd: self.ins[i] = self.ins[i]._replace(imm=self.ins[i].imm * 4)
        self.labels = {self.entry}
        self.indirect = {self.entry}
        for i, x in enumerate(self.ins):
            if x.op in BRANCHES or x.op in ("j", "jal"): self.labels.add(x.target)
        # Pointers to code, by what is in the data and what the code makes of two halves.
        for a in range(text_end, self.base + self.size, 4): self.point(self.word(a))
        high = {}
        for i, x in enumerate(self.ins):
            if x.op == "lui": high[x.rt] = (x.imm, i)
            elif x.op in ("addiu", "ori") and x.rs in high and i - high[x.rs][1] < 64: self.point(high[x.rs][0] + x.imm & 0xFFFFFFFF)
    def waits(self):
        """The heads of loops in which a thread may be waiting for another one: those that call something, or that only
        read memory. There is no interrupt here to take the processor from it, so the translators have it look."""
        heads = set()
        for i, x in enumerate(self.ins):
            pc = self.base + 4 * i
            if (x.op in BRANCHES or x.op == "j") and x.target <= pc and pc - x.target < 4096:
                ops = [y.op for y in self.ins[(x.target - self.base) >> 2:i + 2]]
                if "jal" in ops or "jalr" in ops or not any(o in STORES or o in ("swc1", "swl", "swr", "sv.s", "sv.q", "jr") for o in ops) and any(o in LOADS for o in ops): heads.add(x.target)
        return heads
    def word(self, a): return struct.unpack_from("<I", self.d, a - self.base + self.offset)[0]
    def in_text(self, a): return self.base <= a < self.text_end and not a & 3
    def at(self, a): return self.ins[(a - self.base) >> 2]
    def point(self, a):
        if self.in_text(a): self.labels.add(a); self.indirect.add(a)
    def data(self): return self.d[self.text_end - self.base + self.offset:self.size + self.offset]
