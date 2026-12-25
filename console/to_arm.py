#!/usr/bin/env python3
"""The game's program as ARM11 assembly: to_arm.py <prepared elf> <out dir>, which gets game.s, vfpu.inc and data.bin.

Every register of the PSP has one place throughout, so any jump may go anywhere:

    a0-a3 r0-r3   v0 r4   s0-s3 r5-r8   t0 r9   sp sp   ra lr   the others in the thread's context, at r10
    f0-f30 are s0-s30, but f27 and f31 are in the context; r11, r12, s27 and s31 are free for use within an instruction

$ra holds the address of ARM code, so calls and returns are the processor's own. Pointers to functions in the game's
data stay the PSP's: a jump through one goes by the table at the end (rt_jump). Addresses of data are the PSP's too:
the memory is mapped where the PSP has it.

Halves of addresses and constants are put together here, and not loaded again while a register still has them."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from allegrex import *
from imports import imports, table as import_table
import vfpu_runs

HOME = {4: "r0", 5: "r1", 6: "r2", 7: "r3", 2: "r4", 16: "r5", 17: "r6", 18: "r7", 19: "r8", 8: "r9", 29: "sp", 31: "lr"}
S1, S2, CTX = "r11", "r12", "r10"
# The context: see console/rt/rt.h.
C_R, C_HI, C_LO, C_FCC, C_VCC, C_TMP, C_LR, C_F27, C_F31, C_TICKS = 0, 128, 132, 136, 140, 144, 148, 152, 156, 168
VECTOR = {"vfpu", "lv.s", "sv.s", "lv.q", "sv.q", "mtv"}
# Routines whose object is noted when they are called, in rt_seen: the frame of a song's scene, and the rhythm game's start.
SEEN = [0x0899CF80, 0x0899A44C]
# The program's text routines, which console/ps2/english.c looks at first, and those it calls: as in to_ee.py.
HOOKS = [0x08AEC824, 0x08AEC984, 0x08AEC718, 0x08AEDC38, 0x08AEC24C, 0x08925D64]
CALLED = [0x08AEDC38, 0x08AEC824, 0x08AEE0B8, 0x08AEC718, 0x08B0FD60]
INVERSE = {"eq": "ne", "ne": "eq", "lt": "ge", "ge": "lt", "gt": "le", "le": "gt", "lo": "hs", "hs": "lo", "hi": "ls", "ls": "hi", "mi": "pl", "pl": "mi"}

def rotated(v):
    v &= 0xFFFFFFFF
    for r in range(0, 32, 2):
        if ((v << r | v >> (32 - r)) & 0xFFFFFFFF) < 256: return True
    return False

class Arm:
    def __init__(self, program, stubs):
        self.p, self.stubs, self.out = program, stubs, []
        self.known, self.dirty, self.s2, self.flags = {}, set(), None, None     # flags: (register, condition for 1)
        self.later, self.since, self.vfpu, self.runs = [], 0, [], []
        self.unknown = 0
        self.can, self.wholes = None, []         # see whole()
    def e(self, s): self.out.append("\t" + s); self.since += 1

    # ---- registers
    def load(self, reg, into):
        """The ARM register that has it, after loading it into `into` if it is not in one."""
        if into == S2 and reg not in HOME: self.s2 = None
        if self.settle(reg, into) and reg not in HOME: return into
        if reg in HOME: return HOME[reg]
        if reg == 0: self.e("mov %s, #0" % into)
        else: self.e("ldr %s, [r10, #%d]" % (into, C_R + 4 * reg))
        return into
    def dest(self, reg): return HOME.get(reg, S1)
    def done(self, reg):
        """`reg` was computed into dest(reg)."""
        if reg not in HOME and reg: self.e("str %s, [r10, #%d]" % (S1, C_R + 4 * reg))
        self.forget(reg)
    def forget(self, reg):
        self.known.pop(reg, None); self.dirty.discard(reg)
        if self.flags and self.flags[0] == reg: self.flags = None
    def set(self, reg, value):
        if not reg: return
        value &= 0xFFFFFFFF
        self.forget(reg)
        self.known[reg] = value; self.dirty.add(reg)
        if self.p.in_text(value) and value in self.p.labels: self.p.indirect.add(value)
    def constant(self, into, value):
        value &= 0xFFFFFFFF
        if not rotated(value) and not rotated(~value):
            for r, v in self.known.items():
                if r in self.dirty or r not in HOME: continue
                d = value - v
                if d == 0:
                    if HOME[r] != into: self.e("mov %s, %s" % (into, HOME[r]))
                    return
                if rotated(d) and abs(d) < 1 << 31: self.e("add %s, %s, #%d" % (into, HOME[r], d)); return
                if rotated(-d) and abs(d) < 1 << 31: self.e("sub %s, %s, #%d" % (into, HOME[r], -d)); return
        self.e("ldr %s, =0x%X" % (into, value))
    def settle(self, reg, by=S1):
        if reg not in self.dirty: return False
        v = self.known[reg]
        d = HOME.get(reg, by)
        self.constant(d, v)
        if reg not in HOME: self.e("str %s, [r10, #%d]" % (d, C_R + 4 * reg))
        self.dirty.discard(reg)
        return True
    def settle_all(self):
        for r in sorted(self.dirty): self.settle(r)
    def lose(self): self.known, self.dirty, self.s2, self.flags = {}, set(), None, None
    def add(self, d, a, imm):
        """d = a + imm; flags kept."""
        if imm == 0:
            if d != a: self.e("mov %s, %s" % (d, a))
        elif rotated(imm) and imm > 0: self.e("add %s, %s, #%d" % (d, a, imm))
        elif rotated(-imm): self.e("sub %s, %s, #%d" % (d, a, -imm))
        else:
            op, m = ("add", imm) if imm > 0 else ("sub", -imm)
            self.e("%s %s, %s, #%d" % (op, d, a, m & 0xFF00)); self.e("%s %s, %s, #%d" % (op, d, d, m & 0xFF))

    # ---- memory
    def where(self, x, reach, step=1):
        """An operand for rs + imm."""
        def fits(o): return -reach < o < reach and o % step == 0
        if x.rs in self.known or x.rs == 0:
            at = (self.known.get(x.rs, 0) + x.imm) & 0xFFFFFFFF
            for r, v in self.known.items():
                if r not in self.dirty and r in HOME and fits(at - v): return self.op(HOME[r], at - v)
            if self.s2 is not None and fits(at - self.s2): return self.op(S2, at - self.s2)
            if x.rs in self.dirty:
                base = at & ~0xFF if step == 1 else at & ~0xFF
                self.constant(S2, base); self.s2 = base
                return self.op(S2, at - base)
        b = self.load(x.rs, S2)
        if fits(x.imm): return self.op(b, x.imm)
        lo = x.imm % (reach & ~0xFF if reach > 256 else 256)
        self.add(S2, b, x.imm - lo); self.s2 = None
        return self.op(S2, lo)
    def op(self, b, o): return "[%s, #%d]" % (b, o) if o else "[%s]" % b

    def address(self, x, into=S2):
        if x.rs in self.known: self.constant(into, self.known[x.rs] + x.imm)
        else: self.add(into, self.load(x.rs, into), x.imm)
        if into == S2: self.s2 = None

    # ---- one instruction; False if it spoils the flags
    def one(self, x, pc):
        o, e, k = x.op, self.e, self.known
        keeps = True
        if o in ("nop", "sync", "cache", "mtic", "ctc1"): return True
        if o == "lui": self.set(x.rt, x.imm); return True
        if o in ("addiu", "ori", "xori", "andi") and (x.rs == 0 or x.rs in k):
            v = k.get(x.rs, 0)
            self.set(x.rt, v + x.imm if o == "addiu" else v | x.imm if o == "ori" else v ^ x.imm if o == "xori" else v & x.imm); return True
        if o in ("or", "addu") and (x.rs == 0 or x.rt == 0) and (x.rs or x.rt) in ([0] + list(k)):
            self.set(x.rd, k.get(x.rs or x.rt, 0)); return True
        if o == "addiu":
            if not x.rt: return True
            d = self.dest(x.rt); self.add(d, self.load(x.rs, S1), x.imm); self.done(x.rt)
        elif o in ("ori", "xori", "andi"):
            if not x.rt: return True
            a, d = self.load(x.rs, S1), self.dest(x.rt)
            if o == "andi":
                if x.imm == 0xFFFF: e("uxth %s, %s" % (d, a))
                elif rotated(x.imm): e("and %s, %s, #%d" % (d, a, x.imm))
                elif rotated(~x.imm & 0xFFFF) : e("uxth %s, %s" % (d, a)); e("bic %s, %s, #%d" % (d, d, ~x.imm & 0xFFFF))
                else: self.constant(S2, x.imm); self.s2 = None; e("and %s, %s, r12" % (d, a))
            else:
                n = "orr" if o == "ori" else "eor"
                if rotated(x.imm): e("%s %s, %s, #%d" % (n, d, a, x.imm))
                else: e("%s %s, %s, #%d" % (n, d, a, x.imm & 0xFF00)); e("%s %s, %s, #%d" % (n, d, d, x.imm & 0xFF))
            self.done(x.rt)
        elif o in ("addu", "subu", "and", "or", "xor", "nor"):
            if not x.rd: return True
            d = self.dest(x.rd)
            if x.rt == 0 and o in ("addu", "subu", "or", "xor") or x.rs == 0 and o in ("addu", "or", "xor"):
                a = self.load(x.rs or x.rt, d)
                if a != d: e("mov %s, %s" % (d, a))
            elif x.rs == 0 and o == "subu": e("rsb %s, %s, #0" % (d, self.load(x.rt, S1)))
            elif o == "nor" and (x.rs == 0 or x.rt == 0): e("mvn %s, %s" % (d, self.load(x.rs or x.rt, S1)))
            elif o == "and" and (x.rs == 0 or x.rt == 0): e("mov %s, #0" % d)
            else:
                a = self.load(x.rs, S1); b = self.load(x.rt, S2)
                n = {"addu": "add", "subu": "sub", "and": "and", "or": "orr", "xor": "eor", "nor": "orr"}[o]
                e("%s %s, %s, %s" % (n, d, a, b))
                if o == "nor": e("mvn %s, %s" % (d, d))
            self.done(x.rd)
        elif o in ("sll", "srl", "sra", "rotr"):
            if not x.rd: return True
            d, b = self.dest(x.rd), self.load(x.rt, S1)
            n = {"sll": "lsl", "srl": "lsr", "sra": "asr", "rotr": "ror"}[o]
            e("mov %s, %s, %s #%d" % (d, b, n, x.sa) if x.sa else "mov %s, %s" % (d, b)); self.done(x.rd)
        elif o in ("sllv", "srlv", "srav", "rotrv"):
            a = self.load(x.rs, S1); e("and r11, %s, #31" % a)
            b = self.load(x.rt, S2); d = self.dest(x.rd)
            e("mov %s, %s, %s r11" % (d, b, {"sllv": "lsl", "srlv": "lsr", "srav": "asr", "rotrv": "ror"}[o])); self.done(x.rd)
        elif o in ("slt", "sltu", "slti", "sltiu"):
            rd = x.rt if o.endswith("i") or o == "sltiu" else x.rd
            c = "lt" if o in ("slt", "slti") else "lo"
            a = self.load(x.rs, S1)
            if o in ("slti", "sltiu"): self.compare(a, x.imm)
            else: e("cmp %s, %s" % (a, self.load(x.rt, S2)))
            d = self.dest(rd)
            e("mov %s, #0" % d); e("mov%s %s, #1" % (c, d)); self.done(rd)
            self.flags = (rd, c)
            return False
        elif o in ("mult", "multu"):
            a, b = self.load(x.rs, S1), self.load(x.rt, S2)
            e("%s r11, r12, %s, %s" % ("smull" if o == "mult" else "umull", a, b)); self.s2 = None
            e("str r11, [r10, #%d]" % C_LO); e("str r12, [r10, #%d]" % C_HI)
        elif o in ("div", "divu", "madd", "maddu", "msub", "msubu"):
            a, b = self.load(x.rs, S1), self.load(x.rt, S2)
            if b != S2: e("mov r12, %s" % b)
            if a != S1: e("mov r11, %s" % a)
            self.helper("rt_" + o); keeps = False
        elif o in ("mflo", "mfhi"):
            d = self.dest(x.rd); e("ldr %s, [r10, #%d]" % (d, C_LO if o == "mflo" else C_HI)); self.done(x.rd)
        elif o in ("mtlo", "mthi"): e("str %s, [r10, #%d]" % (self.load(x.rs, S1), C_LO if o == "mtlo" else C_HI))
        elif o in ("clz", "clo"):
            a, d = self.load(x.rs, S1), self.dest(x.rd)
            if o == "clo": e("mvn r11, %s" % a); a = S1
            e("clz %s, %s" % (d, a)); self.done(x.rd)
        elif o in ("seb", "seh", "wsbh", "wsbw"):
            d = self.dest(x.rd); e("%s %s, %s" % ({"seb": "sxtb", "seh": "sxth", "wsbh": "rev16", "wsbw": "rev"}[o], d, self.load(x.rt, S1))); self.done(x.rd)
        elif o == "bitrev":
            b = self.load(x.rt, S1)
            if b != S1: e("mov r11, %s" % b)
            self.helper("rt_bitrev"); d = self.dest(x.rd)
            if d != S1: e("mov %s, r11" % d)
            self.done(x.rd)
        elif o == "ext":
            a, d, n = self.load(x.rs, S1), self.dest(x.rt), x.rd + 1
            if x.sa + n >= 32: e("mov %s, %s, lsr #%d" % (d, a, x.sa) if x.sa else "mov %s, %s" % (d, a))
            elif x.sa == 0 and n <= 8: e("and %s, %s, #%d" % (d, a, (1 << n) - 1))
            else: e("mov %s, %s, lsl #%d" % (d, a, 32 - n - x.sa)); e("mov %s, %s, lsr #%d" % (d, d, 32 - n))
            self.done(x.rt)
        elif o == "ins":
            n = x.rd - x.sa + 1; mask = ((1 << n) - 1) << x.sa & 0xFFFFFFFF
            if n == 32: self.forget(x.rt)
            t = self.load(x.rt, S1); d = self.dest(x.rt)
            if rotated(mask): e("bic r11, %s, #0x%X" % (t, mask))
            else: self.constant(S2, mask); e("bic r11, %s, r12" % t)
            self.s2 = None
            if x.rs:
                a = self.load(x.rs, S2)
                e("mov r12, %s, lsl #%d" % (a, 32 - n) if n < 32 else "mov r12, %s" % a)
                e("orr %s, r11, r12, lsr #%d" % (d, 32 - n - x.sa) if 32 - n - x.sa else "orr %s, r11, r12" % d)
            elif d != S1: e("mov %s, r11" % d)
            self.done(x.rt)
        elif o in ("max", "min"):
            a, b, d = self.load(x.rs, S1), self.load(x.rt, S2), self.dest(x.rd)
            e("cmp %s, %s" % (a, b)); c = "ge" if o == "max" else "le"
            if d == b: e("mov%s %s, %s" % (c, d, a))
            else:
                if d != a: e("mov%s %s, %s" % (c, d, a))
                e("mov%s %s, %s" % (INVERSE[c], d, b))
            self.done(x.rd); keeps = False
        elif o in ("movz", "movn"):
            t = self.load(x.rt, S1); e("cmp %s, #0" % t); c = "eq" if o == "movz" else "ne"
            self.settle(x.rd)
            a = self.load(x.rs, S1)
            e("mov%s %s, %s" % (c, HOME[x.rd], a) if x.rd in HOME else "str%s %s, [r10, #%d]" % (c, a, 4 * x.rd)); self.forget(x.rd); keeps = False
        elif o in LOADS:
            n = LOADS[o]; at = self.where(x, 4096 if o in ("lw", "lbu", "ll") else 256)
            if x.rt:
                e("%s %s, %s" % ({"lb": "ldrsb", "lbu": "ldrb", "lh": "ldrsh", "lhu": "ldrh", "lw": "ldr", "ll": "ldr"}[o], self.dest(x.rt), at)); self.done(x.rt)
        elif o in STORES:
            v = self.load(x.rt, S1); at = self.where(x, 256 if o == "sh" else 4096)
            e("%s %s, %s" % ({"sb": "strb", "sh": "strh", "sw": "str", "sc": "str"}[o], v, at))
            if o == "sc": self.set(x.rt, 1)
        elif o in ("lwl", "lwr", "swl", "swr"):
            v = self.load(x.rt, S1); self.address(x)
            if v != S1: e("mov r11, %s" % v)
            self.helper("rt_" + o); keeps = False
            if o[0] == "l":
                d = self.dest(x.rt)
                if d != S1: e("mov %s, r11" % d)
                self.done(x.rt)
        elif o == "lwc1":
            at, f = self.where(x, 1024, 4), self.fdest(x.rt); e("vldr %s, %s" % (f, at)); self.fdone(x.rt)
        elif o == "swc1":
            f = self.f(x.rt, "s27"); e("vstr %s, %s" % (f, self.where(x, 1024, 4)))
        elif o == "mtc1": e("vmov %s, %s" % (self.fdest(x.rd), self.load(x.rt, S1))); self.fdone(x.rd)
        elif o == "mfc1":
            if x.rt: e("vmov %s, %s" % (self.dest(x.rt), self.f(x.rd, "s27"))); self.done(x.rt)
        elif o == "mfic": self.set(x.rt, 1)
        elif o == "cfc1": self.set(x.rt, 0)
        elif o in ("add.s", "sub.s", "mul.s", "div.s"):
            a, b = self.f(x.rd, "s27"), self.f(x.rt, "s31")
            e("v%s.f32 %s, %s, %s" % (o[:3], self.fdest(x.sa), a, b)); self.fdone(x.sa)
        elif o in ("sqrt.s", "abs.s", "neg.s"): e("v%s.f32 %s, %s" % (o[:-2], self.fdest(x.sa), self.f(x.rd, "s27"))); self.fdone(x.sa)
        elif o == "mov.s": e("vmov.f32 %s, %s" % (self.fdest(x.sa), self.f(x.rd, "s27"))); self.fdone(x.sa)
        elif o == "cvt.s.w": e("vcvt.f32.s32 %s, %s" % (self.fdest(x.sa), self.f(x.rd, "s27"))); self.fdone(x.sa)
        elif o in ("trunc.w.s", "cvt.w.s", "round.w.s"): e("%s.s32.f32 %s, %s" % ("vcvt" if o == "trunc.w.s" else "vcvtr", self.fdest(x.sa), self.f(x.rd, "s27"))); self.fdone(x.sa)
        elif o in ("floor.w.s", "ceil.w.s"):
            a = self.f(x.rd, "s27")
            e("vcvt.s32.f32 s31, %s" % a); e("vmov r11, s31"); e("vcvt.f32.s32 s31, s31"); e("vcmp.f32 s31, %s" % a); e("vmrs APSR_nzcv, fpscr")
            e("subgt r11, r11, #1" if o[0] == "f" else "addmi r11, r11, #1"); e("vmov %s, r11" % self.fdest(x.sa)); self.fdone(x.sa); keeps = False
        elif o == "c.cond":
            e("vcmp.f32 %s, %s" % (self.f(x.rd, "s27"), self.f(x.rt, "s31"))); e("vmrs APSR_nzcv, fpscr")
            self.flags = ("fcc", {2: "eq", 12: "mi", 14: "ls"}[x.imm]); return False
        elif o in ("vfpu", "lv.s", "sv.s", "lv.q", "sv.q", "mfv", "mtv"):
            # The vector unit is seldom used, and has its registers in the context: C does it. See vfpu.inc.
            n = len(self.vfpu); self.vfpu.append((pc, x))
            self.settle_all()
            if o[:3] in ("lv.", "sv."): self.address(x)
            if o == "mtv":
                b = self.load(x.rt, S2)
                if b != S2: e("mov r12, %s" % b)
            e("str lr, [r10, #%d]" % C_LR); e("ldr r11, =vfpu_%08X" % pc); e("bl rt_vfpu"); e("ldr lr, [r10, #%d]" % C_LR); self.s2 = None
            if o == "mfv" and x.rt: e("ldr %s, [r10, #%d]" % (self.dest(x.rt), C_TMP)); self.done(x.rt)
            keeps = False
        elif o in ("break", "?", "syscall"):
            self.unknown += o == "?"
            e("ldr r11, =0x%08X" % pc); e("bl rt_break"); keeps = False
        else: raise Exception("%08X %s" % (pc, o))
        if not keeps: self.flags = None
        return keeps
    def together(self, a):
        """The vector unit's instructions from `a` on are one function in C, which finds the program's registers in the
        context: gives where they end, or `a` if there are not two of them."""
        p, items, e = self.p, [], a
        while e < p.text_end and (e == a or e not in p.labels) and p.at(e).op in VECTOR: items.append((e, p.at(e))); e += 4
        if len(items) < 2: return a
        self.runs.append(items); self.settle_all()
        for r in sorted({x.rt if x.op == "mtv" else x.rs for pc, x in items if x.op != "vfpu"}):
            if r in HOME: self.e("str %s, [r10, #%d]" % (HOME[r], C_R + 4 * r))
        self.e("str lr, [r10, #%d]" % C_LR); self.e("ldr r11, =vrun_%08X" % a); self.e("bl rt_vfpu"); self.e("ldr lr, [r10, #%d]" % C_LR)
        self.s2 = self.flags = None
        return e
    def whole(self, a):
        """A routine of the vector library: it takes pointers, works on them and returns. It becomes a C function that is
        called as the program calls it, $a0-$a3 being r0-r3, and by the PSP's own rules nobody minds what it does to those and f0-f15."""
        p, e, items, back, bits = self.p, a, [], False, None
        while p.in_text(e) and (e == a or e not in p.labels):
            x = p.at(e)
            if x.op in VECTOR: items.append((e, x))
            elif not items and x.op == "addu" and (x.rs, x.rt, x.rd) == (4, 0, 2): back = True
            elif not items and x.op == "mfc1" and bits is None and p.at(e).word >> 11 & 31 < 16: bits = (x.rt, p.at(e).word >> 11 & 31)
            else: break
            e += 4
        if len(items) < 2 or p.at(e).op != "jr" or p.at(e).rs != RA or p.at(e + 4).op != "nop" or e in p.labels or e + 4 in p.labels: return a
        uses = {x.rt if x.op == "mtv" else x.rs for pc, x in items if x.op != "vfpu"}
        if not uses <= {4, 5, 6, 7} | ({bits[0]} if bits else set()) or (bits and 7 in uses): return a
        if self.can is not None and a not in self.can: return a
        self.settle_all()
        if back: self.e("mov r4, r0")
        if bits: self.e("vmov r3, s%d" % bits[1])
        self.e("b vwhole_%08X" % a); self.lose(); self.wholes.append((a, items, bits))
        return e + 8
    def helper(self, name):
        self.e("str lr, [r10, #%d]" % C_LR); self.e("bl " + name); self.e("ldr lr, [r10, #%d]" % C_LR); self.s2 = None
    def f(self, n, into):
        if n in (27, 31): self.e("vldr %s, [r10, #%d]" % (into, C_F27 if n == 27 else C_F31)); return into
        return "s%d" % n
    def fdest(self, n): return "s27" if n in (27, 31) else "s%d" % n
    def fdone(self, n):
        if n in (27, 31): self.e("vstr s27, [r10, #%d]" % (C_F27 if n == 27 else C_F31))
    def compare(self, a, imm):
        if rotated(imm): self.e("cmp %s, #%d" % (a, imm))
        elif rotated(-imm): self.e("cmn %s, #%d" % (a, -imm))
        else: self.constant(S2, imm); self.s2 = None; self.e("cmp %s, r12" % a)

    # ---- jumps
    def name(self, a):
        if a == 0: return "rt_null"                 # functions the game was built without
        if a in self.stubs: return "hle_%08X" % a
        if not self.p.in_text(a): raise Exception("jump to %08X" % a)
        return ".L%08X" % a
    def condition(self, x):
        """Sets the flags for a branch, and gives the condition on which it is taken."""
        o = x.op.rstrip("l") if x.op not in ("bnel", "beql", "blezl", "bgtzl", "bltzl", "bgezl") else x.op[:-1]
        if o in ("bc1t", "bc1f"):
            assert self.flags and self.flags[0] == "fcc", "a branch without its comparison"
            c = self.flags[1]; return c if o == "bc1t" else INVERSE[c]
        if o in ("bvt", "bvf"):
            self.e("ldr r11, [r10, #%d]" % C_VCC); self.e("tst r11, #%d" % (1 << (x.word >> 18 & 7))); return "ne" if o == "bvt" else "eq"
        if o in ("beq", "bne"):
            if x.rs == x.rt: return "al" if o == "beq" else "nv"
            if x.rs == 0 or x.rt == 0:
                r = x.rs or x.rt
                if self.flags and self.flags[0] == r: return self.flags[1] if o == "bne" else INVERSE[self.flags[1]]
                self.e("cmp %s, #0" % self.load(r, S1))
            else:
                for r, q in ((x.rs, x.rt), (x.rt, x.rs)):
                    if q in self.dirty and (rotated(self.known[q]) or rotated(-self.known[q])):
                        v = self.known[q]; a = self.load(r, S1); self.compare(a, v if rotated(v) else v - (1 << 32)); break
                else: a = self.load(x.rs, S1); self.e("cmp %s, %s" % (a, self.load(x.rt, S2)))
            return "eq" if o == "beq" else "ne"
        self.e("cmp %s, #0" % self.load(x.rs, S1))
        return {"blez": "le", "bgtz": "gt", "bltz": "lt", "bgez": "ge"}[o]
    def writes(self, d, reg):
        if d.op in ("nop",): return False
        if d.op in STORES or d.op in ("swc1", "lwc1", "mtc1", "cache", "sv.s", "sv.q", "swl", "swr"): return False
        return (d.rd if d.op in SPECIAL.values() or d.op in ("rotr", "rotrv", "seb", "seh", "wsbh", "wsbw", "bitrev") else d.rt) == reg
    def jump(self, x, pc):
        d, dpc = self.p.at(pc + 4), pc + 4
        o = x.op
        if o in ("j", "jal", "jr", "jalr"):
            if o in ("jr", "jalr"):
                reg = x.rs
                back = o == "jr" and reg == RA
                assert not (back and self.writes(d, RA)), hex(pc)
                known = self.known.get(reg)
                if not back and self.writes(d, reg):
                    self.e("str %s, [r10, #%d]" % (self.load(reg, S1), C_TMP)); self.one(d, dpc); self.settle_all(); self.e("ldr r12, [r10, #%d]" % C_TMP)
                else:
                    self.one(d, dpc); self.settle_all()
                    if not back:
                        a = self.load(reg, S2)
                        if a != S2: self.e("mov r12, %s" % a)
                self.e("bx lr" if back else "b rt_jump" if o == "jr" else "bl rt_jump")
            else:
                assert not (o == "jal" and d.op == "sw" and d.rt == RA), hex(pc)
                self.one(d, dpc); self.settle_all()
                self.e("%s %s" % ("b" if o == "j" else "bl", self.name(x.target)))
            self.lose()
            return o not in ("jal", "jalr")
        likely = o.endswith("l") and o != "bltzal"
        if likely:
            c = self.condition(x); self.settle_all()
            if c != "al": self.e("b%s 1f" % INVERSE[c])
            self.one(d, dpc); self.settle_all(); self.e("b %s" % self.name(x.target))
            if c != "al": self.out.append("1:")
            self.lose()
            return c == "al"
        c = self.condition(x)
        if c in ("al", "nv"):
            self.one(d, dpc); self.settle_all()
            if c == "al": self.e("b %s" % self.name(x.target)); self.lose()
            return c == "al"
        keep, mark = (dict(self.known), set(self.dirty)), len(self.out)
        flags, s2, nv, since, unknown = self.flags, self.s2, len(self.vfpu), self.since, self.unknown
        if not self.one(d, dpc):                    # it needs the flags itself: keep the decision elsewhere
            del self.out[mark:], self.vfpu[nv:]
            self.known, self.dirty, self.flags, self.s2, self.since, self.unknown = keep[0], keep[1], flags, s2, since, unknown
            self.e("mov r11, #0"); self.e("mov%s r11, #1" % c); self.e("str r11, [r10, #%d]" % C_TMP); self.flags = None
            self.one(d, dpc); self.settle_all()
            self.e("ldr r11, [r10, #%d]" % C_TMP); self.e("cmp r11, #0"); c = "ne"
        self.settle_all()
        self.e("b%s %s" % (c, self.name(x.target)))
        self.flags = None
        return False

    def pool(self, jump):
        if jump: self.e("b 1f")
        self.out.append("\t.ltorg")
        if jump: self.out.append("1:")
        self.since = 0

    def run(self):
        p, jumps = self.p, BRANCHES | {"j", "jal", "jr", "jalr"}
        a, waits = p.base, p.waits()
        while a < p.text_end:
            x = p.at(a)
            if a in p.labels:
                self.settle_all(); self.lose(); self.out.append(".L%08X:" % a)
                if a in waits:
                    self.e("ldr r11, [r10, #%d]" % C_TICKS); self.e("subs r11, r11, #1"); self.e("str r11, [r10, #%d]" % C_TICKS)
                    self.e("strmi lr, [r10, #%d]" % C_LR); self.e("blmi rt_tick")
                if a in HOOKS: self.e("mov r12, #%d" % HOOKS.index(a)); self.e("b rt_hook"); self.out.append("G%08X:" % a)
            if x.op in ("addu", "mfc1") or x.op in VECTOR:
                b = self.whole(a) if a in p.labels else a
                if b != a: a = b; continue
            if a in SEEN: self.e("ldr r11, =rt_seen"); self.e("str r0, [r11, #%d]" % (4 * SEEN.index(a)))
            if x.op in jumps:
                slot = a + 4 in p.labels
                ended = self.jump(x, a)
                if slot:                            # the slot is jumped to as well: it is there twice
                    if not ended: self.e("b 2f")
                    self.lose(); self.out.append(".L%08X:" % (a + 4)); self.one(p.at(a + 4), a + 4); self.settle_all(); self.lose()
                    if not ended: self.out.append("2:")
                    ended = False
                a += 8
                if ended and self.since > 300: self.pool(False)
            else:
                b = self.together(a) if x.op in VECTOR else a
                if b == a: self.one(x, a); b += 4
                a = b
            if self.since > 560: self.settle_all(); self.pool(True)
        self.settle_all(); self.e("ldr r11, =0x%08X" % a); self.e("bl rt_break")

HEAD = """@ Made of the game's program by console/to_arm.py. Not to be given to anybody.
	.syntax unified
	.arch armv6k
	.fpu vfpv2
	.arm
	.text
	.align 2
	.globl game_text
game_text:
"""

def table(entries, name):
    """The PSP's addresses of code that is jumped to by pointer, and where that is here: see rt_jump."""
    bits = max(4, (len(entries) * 2).bit_length()); size = 1 << bits
    slot, worst = [None] * (size + 64), 0
    for a in entries:
        i, n = (a * 0x9E3779B1 & 0xFFFFFFFF) >> 32 - bits, 0
        while slot[i]: i += 1; n += 1
        slot[i] = a; worst = max(worst, n)
    out = ["\t.ltorg", "\t.section .rodata", "\t.align 3", "\t.globl jump_table, jump_shift", "jump_shift: .word %d, 0" % (32 - bits), "jump_table:"]
    out += ["\t.word 0x%08X, %s" % (a, name(a)) if a else "\t.word 0, 0" for a in slot]
    assert slot[-1] is None
    print("%d places are jumped to by pointer; at most %d steps to find one" % (len(entries), worst))
    return out

def vfpu_c(items, folder=None):
    """A C function for each instruction of the vector unit, by psprecomp's own."""
    import glob, re
    want = {pc: x for pc, x in items}
    text = {}
    files = os.path.join(folder or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build/game/generated"), "megpoid_funcs_*.c")
    for f in glob.glob(files):
        s = open(f).read().split("\n")
        for i, l in enumerate(s):
            m = re.match(r"\s+/\* ([0-9A-F]{8})  ", l)
            if m and int(m[1], 16) in want: text[int(m[1], 16)] = s[i + 1].strip()
    out = []
    for pc, x in sorted(want.items()):
        t = text[pc]
        t = re.sub(r"r_\w+ \+ -?\d+", "value", t)
        t = re.sub(r"^r_\w+ = ", "psp_cpu.tmp = ", t); t = re.sub(r"\br_\w+\b", "value", t)
        assert "unimplemented" not in t, "%08X %s" % (pc, t)
        out.append("void vfpu_%08X(psp_cpu_state *ctx, uint32_t value) { (void)value; %s }" % (pc, t))
    return out

if __name__ == "__main__":
    p = Program(sys.argv[1]); out = sys.argv[2]
    calls = imports(sys.argv[1])
    stubs = {a: (nid, name) for a, nid, lib, name in calls}
    assert all(a in p.labels for a in SEEN)
    p.labels.update(HOOKS + CALLED); p.indirect.update(CALLED)
    # The vector library's routines first: those that vfpu_runs can write out are functions of their own.
    trial = Arm(p, stubs); trial.run()
    found = [(pc, x) for a, items, bits in trial.wholes for pc, x in items]
    texts = dict((int(l[10:18], 16), l[l.index("(void)value; ") + 13:-2]) for l in vfpu_c(found, *sys.argv[3:4]))
    vfpu_runs_texts = texts
    before, wholes = vfpu_runs.prefixes(texts, p.labels), {}
    for a, items, bits in trial.wholes:
        name = lambda r: "a3" if bits and r == bits[0] else "a%d" % (r - 4)
        value = lambda x: "0" if x.op == "vfpu" else name(x.rt) if x.op == "mtv" else "((%s + %d) & 0x3FFFFFFFu)" % (name(x.rs), x.imm)
        c = vfpu_runs.whole("vwhole_%08X" % a, "\n".join("    " + vfpu_runs.statement(texts[pc], value(x), before[pc]) for pc, x in items if not texts[pc].startswith("psp_vfpu_set_prefix")))
        if c: wholes[a] = c
    g = Arm(p, stubs); g.can = set(wholes); g.run()
    os.makedirs(out, exist_ok=True)
    with open(out + "/game.s", "w") as f:
        f.write(HEAD); f.write("\n".join(g.out)); f.write("\n")
        for n, (a, (nid, name)) in enumerate(sorted(stubs.items())): f.write("hle_%08X: ldr r12, =%d\n\tb rt_hle\n" % (a, n))
        f.write("\n".join(table(sorted(p.indirect | set(stubs)), g.name))); f.write("\n")
        f.write("\t.globl game_data, game_data_end, game_entry, game_heap\ngame_entry: .word 0x%08X\ngame_heap: .word 0x%08X\n\t.align 4\ngame_data: .incbin \"data.bin\"\ngame_data_end: .byte 0\n" % (p.entry, p.base + p.memory))
        f.write("\t.align 2\n\t.globl game_hooks\ngame_hooks: .word %s\n" % ",".join("G%08X" % a for a in HOOKS))
        f.write(import_table(stubs))
        f.write("\t.section .note.GNU-stack, \"\", %progbits\n")
    texts = [(int(l[10:18], 16), l[l.index("(void)value; ") + 13:-2]) for l in vfpu_c(g.vfpu + [i for run in g.runs for i in run], *sys.argv[3:4])]
    value = lambda x: "0" if x.op == "vfpu" else "ctx->r[%d]" % x.rt if x.op == "mtv" else "((ctx->r[%d] + %d) & 0x3FFFFFFFu)" % (x.rs, x.imm)     # it uses the mirror that goes around the cache
    open(out + "/vfpu.inc", "w").write(vfpu_runs.functions(dict(texts), p.labels, [pc for pc, x in g.vfpu], g.runs, value, address="(value & 0x3FFFFFFFu)") + vfpu_runs.WHOLE + "\n".join(wholes.values()) + "\n")
    open(out + "/vfpu_check.inc", "w").write(vfpu_runs.functions(dict(vfpu_runs_texts), p.labels, [], [i for a, i, b in trial.wholes if a in wholes], value))      # for tests/vfpu_whole.py
    open(out + "/data.bin", "wb").write(p.data())
    print("%d routines of the vector unit are functions of their own" % len(wholes))
    print("%d instructions became %d, %d left out" % (len(p.ins), sum(l[0] == "\t" and l[1] != "." for l in g.out), g.unknown))
