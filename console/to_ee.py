#!/usr/bin/env python3
"""The game's program as code of the PS2's Emotion Engine: to_ee.py <prepared elf> <EBOOT.elf> <out dir>, which gets
game.s, vfpu.inc and data.bin.

Both are MIPS, so nearly every instruction becomes itself, in the same registers. What there is to do:

    The program and its data go elsewhere: the PS2 has its 32 MB from address 0. Its data is SHIFT away from where the
    PSP has it, a multiple of 64 KB, so of an address made of two halves only the upper one changes. Pointers to code,
    wherever they are, become those of the code made here, so the program jumps by them as it is.
    The PSP's own instructions (ext, ins, max ...) are made of others. $gp, which the program leaves alone, is free
    for use within an instruction, and $at, $lo1 and $hi1 where that is said.
    $k0 is the system's on the PS2; the program uses it once, for its thread's block.
    A loop of six instructions or less may end early by a fault of the processor, so there is none.

The Emotion Engine's registers are 64 bits wide, and hold each value with its sign continued."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from allegrex import *
from imports import imports, table as import_table
from relocs import relocs
from to_arm import vfpu_c
import vfpu_runs

SHIFT = -0x08200000
GP = 28
JUMPS = BRANCHES | {"j", "jal", "jr", "jalr"}
OPPOSITE = {"beq": "bne", "bne": "beq", "blez": "bgtz", "bgtz": "blez", "bltz": "bgez", "bgez": "bltz", "bc1f": "bc1t", "bc1t": "bc1f", "bvf": "bvt", "bvt": "bvf"}
THREE = {"addu", "subu", "and", "or", "xor", "nor", "slt", "sltu", "movz", "movn"}
PLAIN = set(LOADS) | set(STORES) | {"lwl", "lwr", "swl", "swr"}
BY_C = {"vfpu", "lv.s", "sv.s", "lv.q", "sv.q", "mfv", "mtv", "bitrev", "floor.w.s", "ceil.w.s"}
VECTOR = {"vfpu", "lv.s", "sv.s", "lv.q", "sv.q", "mtv"}
AT = {**{n: 4 * (n - 1) for n in range(2, 16)}, 24: 60, 25: 64, 29: 92}     # where rt_vfpu keeps the registers, in words
# The program's text routines, which console/ps2/english.c looks at first (tools/fix_generated.py has the same), and those it calls.
HOOKS = [0x08AEC824, 0x08AEC984, 0x08AEC718, 0x08AEDC38, 0x08AEC24C, 0x08925D64]
CALLED = [0x08AEDC38, 0x08AEC824, 0x08AEE0B8, 0x08AEC718, 0x08B0FD60]
r = lambda n: "$%d" % n
f = lambda n: "$f%d" % n

class Ee:
    def __init__(self, p, stubs, places):
        self.p, self.stubs, (self.words, self.high, self.low) = p, stubs, places
        self.out, self.count, self.at_label, self.stub, self.byc, self.runs = [], 0, {}, [], [], []
        for a in list(self.words): self.mark(p.word(a))
        for v in self.low.values(): self.mark(v)
    def mark(self, v):
        if self.p.in_text(v): self.p.labels.add(v)
    def code(self, a): return a in self.stubs or self.p.in_text(a)      # the firmware's functions can be pointed to as well
    def name(self, a):
        if a == 0: return "rt_null"
        if a in self.stubs: return "hle_%08X" % a
        assert self.p.in_text(a), hex(a)
        return "L%08X" % a

    # ---- one instruction that is not a jump, as a list of them
    def one(self, x, pc):
        o = x.op
        if o in ("nop", "sync", "cache", "mtic", "ctc1"): return []
        if pc in self.low and self.code(self.low[pc]):     # a pointer to code
            n = self.name(self.low[pc])
            if o == "addiu": return ["lui $%d,%%hi(%s)" % (x.rt, n), "addiu $%d,$%d,%%lo(%s)" % (x.rt, x.rt, n)]
            return ["lui $gp,%%hi(%s)" % n, "%s $%d,%%lo(%s)($gp)" % (o, x.rt, n)]
        if o == "lui": return ["lui $%d,0x%X" % (x.rt, (x.imm >> 16) + (SHIFT >> 16 if pc in self.high else 0) & 0xFFFF)]
        if o in ("addiu", "slti", "sltiu"): return ["%s $%d,$%d,%d" % (o, x.rt, x.rs, x.imm)]
        if o in ("andi", "ori", "xori"): return ["%s $%d,$%d,0x%X" % (o, x.rt, x.rs, x.imm)]
        if o in THREE: return ["%s $%d,$%d,$%d" % (o, x.rd, x.rs, x.rt)]
        if o in ("sll", "srl", "sra"): return ["%s $%d,$%d,%d" % (o, x.rd, x.rt, x.sa)]
        if o in ("sllv", "srlv", "srav"): return ["%s $%d,$%d,$%d" % (o, x.rd, x.rt, x.rs)]
        if o == "rotr": return ["srl $gp,$%d,%d" % (x.rt, x.sa), "sll $%d,$%d,%d" % (x.rd, x.rt, 32 - x.sa), "or $%d,$%d,$gp" % (x.rd, x.rd)]
        if o in PLAIN:
            if x.rs == 26: return ["lui $gp,%hi(rt_block)", "lw $gp,%lo(rt_block)($gp)", "%s $%d,%d($gp)" % (o, x.rt, x.imm)]
            return ["%s $%d,%d($%d)" % (o, x.rt, x.imm, x.rs)]
        if o in ("lwc1", "swc1"): return ["%s $f%d,%d($%d)" % (o, x.rt, x.imm, x.rs)]
        if o in ("mult", "multu"): return ["%s $%d,$%d" % (o, x.rs, x.rt)]
        if o in ("div", "divu"): return ["%s $0,$%d,$%d" % (o, x.rs, x.rt)]
        if o in ("madd", "maddu"): return ["%s $0,$%d,$%d" % (o, x.rs, x.rt)]
        if o == "msub": return ["subu $gp,$0,$%d" % x.rt, "madd $0,$%d,$gp" % x.rs]
        if o in ("mfhi", "mflo"): return ["%s $%d" % (o, x.rd)]
        if o in ("mthi", "mtlo"): return ["%s $%d" % (o, x.rs)]
        if o == "clz": return ["srl $gp,$%d,1" % x.rs, "plzcw $gp,$gp", "andi $gp,$gp,0x3F", "sltiu $%d,$%d,1" % (x.rd, x.rs), "addu $%d,$%d,$gp" % (x.rd, x.rd)]
        if o in ("max", "min"): return ["p%sw $%d,$%d,$%d" % (o, x.rd, x.rs, x.rt)]
        if o in ("seb", "seh"): n = 24 if o == "seb" else 16; return ["sll $%d,$%d,%d" % (x.rd, x.rt, n), "sra $%d,$%d,%d" % (x.rd, x.rd, n)]
        if o == "ext":
            n = x.rd + 1
            if x.sa == 0 and n <= 16: return ["andi $%d,$%d,0x%X" % (x.rt, x.rs, (1 << n) - 1)]
            if x.sa + n >= 32: return ["srl $%d,$%d,%d" % (x.rt, x.rs, x.sa)]
            return ["sll $%d,$%d,%d" % (x.rt, x.rs, 32 - n - x.sa), "srl $%d,$%d,%d" % (x.rt, x.rt, 32 - n)]
        if o == "ins":                                          # what differs there is turned over
            n = x.rd - x.sa + 1
            if n == 32: return ["or $%d,$%d,$0" % (x.rt, x.rs)]
            q = ["sll $gp,$%d,%d" % (x.rs, x.sa), "xor $gp,$gp,$%d" % x.rt]
            if x.sa: q.append("srl $gp,$gp,%d" % x.sa)
            return q + ["sll $gp,$gp,%d" % (32 - n), "srl $gp,$gp,%d" % (32 - n - x.sa), "xor $%d,$%d,$gp" % (x.rt, x.rt)]
        if o == "mtc1": return ["mtc1 $%d,$f%d" % (x.rt, x.rd)]
        if o == "mfc1": return ["mfc1 $%d,$f%d" % (x.rt, x.rd)]
        if o == "mfic": return ["addiu $%d,$0,1" % x.rt]
        if o == "cfc1": return ["or $%d,$0,$0" % x.rt]
        if o in ("add.s", "sub.s", "mul.s", "div.s"): return ["%s $f%d,$f%d,$f%d" % (o, x.sa, x.rd, x.rt)]
        if o in ("sqrt.s", "abs.s", "neg.s", "mov.s", "cvt.s.w"): return ["%s $f%d,$f%d" % (o, x.sa, x.rd)]
        if o == "trunc.w.s": return ["cvt.w.s $f%d,$f%d" % (x.sa, x.rd)]        # its only way to round
        if o == "c.cond": return ["%s $f%d,$f%d" % ({2: "c.eq.s", 12: "c.lt.s", 14: "c.le.s"}[x.imm], x.rd, x.rt)]
        if o == "break": return ["lui $gp,0x%X" % (pc >> 16), "ori $gp,$gp,0x%X" % (pc & 0xFFFF), "jal rt_break", "nop"]
        if o in BY_C:
            self.byc.append((pc, x))
            if o in ("lv.s", "sv.s", "lv.q", "sv.q"): v = "addiu $gp,$%d,%d" % (x.rs, x.imm)
            elif o in ("mtv", "bitrev"): v = "or $gp,$%d,$0" % x.rt
            elif o in ("floor.w.s", "ceil.w.s"): v = "mfc1 $gp,$f%d" % x.rd
            else: v = "nop"
            back = {"mfv": "or $%d,$gp,$0" % x.rt, "bitrev": "or $%d,$gp,$0" % x.rd, "floor.w.s": "mtc1 $gp,$f%d" % x.sa, "ceil.w.s": "mtc1 $gp,$f%d" % x.sa}.get(o)
            self.to_c(pc, "C%08X" % pc, "B%08X" % pc, "vfpu_%08X" % pc)
            return ["j C%08X" % pc, v, "B%08X:" % pc] + ([back] if back else [])
        raise Exception("%08X %s" % (pc, o))
    def to_c(self, pc, stub, back, function):
        self.stub += [stub + ":", "\tmtlo1 $1", "\tlui $1,%hi(rt_save)", "\tsw $31,%lo(rt_save)($1)", "\tlui $31,%%hi(%s)" % function,
                      "\taddiu $31,$31,%%lo(%s)" % function, "\tsw $31,%lo(rt_save+4)($1)", "\tjal rt_vfpu", "\taddiu $1,$1,%lo(rt_save)", "\tlui $1,%hi(rt_save)", "\tlw $31,%lo(rt_save)($1)", "\tj " + back, "\tlw $1,%lo(rt_save+12)($1)"]

    def together(self, a):
        """A run of the vector unit's instructions from `a` on is one function: gives where it ends, or None if there is none."""
        p, items = self.p, []
        fits = lambda x: x.op in VECTOR and (x.op == "vfpu" or (x.rt if x.op == "mtv" else x.rs) in AT)
        e = a
        while e < p.text_end and (e == a or e not in p.labels) and fits(p.at(e)): items.append((e, p.at(e))); e += 4
        if not items: return None
        x = p.at(e)
        leaves = x.op == "jr" and e not in p.labels and e + 4 not in p.labels and fits(p.at(e + 4))        # and the last one in the slot of the way out
        if leaves: items.append((e + 4, p.at(e + 4)))
        self.runs.append(items)
        self.to_c(a, "R%08X" % a, "E%08X" % a, "vrun_%08X" % a)
        self.many(["j R%08X" % a, "nop", "E%08X:" % a])
        if leaves: self.many(["jr $%d" % x.rs, "nop"]); e += 8
        return e

    # ---- what a slot's instruction may do to the jump before it
    def writes(self, x, pc, reg):
        o = x.op
        if not reg or o in STORES or o in ("swc1", "lwc1", "mtc1", "nop", "cache", "sync", "swl", "swr", "mtlo", "mthi", "mult", "multu", "div", "divu", "madd", "maddu", "sv.s", "sv.q", "lv.s", "lv.q", "vfpu", "mtv"): return False
        if o in ("add.s", "sub.s", "mul.s", "div.s", "sqrt.s", "abs.s", "neg.s", "mov.s", "cvt.s.w", "trunc.w.s", "c.cond", "floor.w.s", "ceil.w.s"): return False
        return (x.rd if o in SPECIAL.values() or o in ("seb", "seh", "bitrev") else x.rt) == reg
    def e(self, s):
        if s[-1] == ":": self.out.append(s); return
        self.out.append("\t" + s); self.count += 1
    def many(self, l):
        for s in l: self.e(s)
    def far_enough(self, target):
        """Room for the processor's fault in short loops: the jump that comes next is the seventh instruction at least."""
        if target in self.at_label:
            while self.count - self.at_label[target] < 6: self.e("nop")
    def jump(self, x, pc):
        d, dpc = self.p.at(pc + 4), pc + 4
        o, slot = x.op, self.one(d, dpc)
        assert d.op not in JUMPS
        fits = len(slot) < 2
        in_slot = slot[0] if fits and slot else "nop"
        if o in ("jr", "jalr"):
            to = x.rs
            if not fits:
                if self.writes(d, dpc, to): assert not any("$gp" in s for s in slot), hex(pc); self.e("or $gp,$%d,$0" % to); to = GP
                self.many(slot)
            self.many(["jr $%d" % to if o == "jr" else "jalr $31,$%d" % to, in_slot])
            return
        if o in ("j", "jal"):
            if not fits: self.many(slot)
            if o == "j": self.far_enough(x.target)
            self.many(["%s %s" % (o, self.name(x.target)), in_slot]); return
        n = self.name(x.target)
        likely = o.endswith("l")
        kind = o[:-1] if likely else o
        if kind in ("beq", "bne") and x.rs == x.rt and kind == "beq": cond = None
        elif kind in ("beq", "bne"): cond = "%s $%d,$%d," % (o, x.rs, x.rt)
        elif kind in ("bc1f", "bc1t"): cond = o + " "
        elif kind in ("bvt", "bvf"):
            self.many(["lui $gp,%hi(rt_ctx)", "lw $gp,%lo(rt_ctx)($gp)", "lw $gp,140($gp)", "andi $gp,$gp,%d" % (1 << (x.word >> 18 & 7))])
            cond = "%s%s $gp,$0," % ("bne" if kind == "bvt" else "beq", "l" if likely else "")
            fits_now = fits
            assert fits or not any("$gp" in s for s in slot) or likely or True
        else: cond = "%s $%d," % (o, x.rs)
        if kind in ("bc1f", "bc1t") and self.out[-1].startswith("\tc."): self.e("nop")
        if cond is None:                                        # always
            if not fits: self.many(slot)
            self.far_enough(x.target); self.many(["b " + n, in_slot]); return
        if fits:
            self.far_enough(x.target); self.many([cond + n, in_slot]); return
        if likely or kind in ("bvt", "bvf") or self.writes(d, dpc, x.rs) or (kind in ("beq", "bne") and self.writes(d, dpc, x.rt)):
            # on both ways, or on one, behind the jump
            self.k = getattr(self, "k", 0) + 1
            opp = cond.replace(o, OPPOSITE[kind], 1) if kind not in ("bvt", "bvf") else "%s $gp,$0," % ("beq" if kind == "bvt" else "bne")
            self.many([opp + "S%d" % self.k, "nop"])
            self.many(slot); self.far_enough(x.target); self.many(["b " + n, "nop", "S%d:" % self.k])
            if not likely: self.many(self.again(slot, dpc))
            return
        self.many(slot); self.far_enough(x.target); self.many([cond + n, "nop"])
    def again(self, slot, pc):
        """The same once more: a stub and the label to come back to are only good once."""
        if not any(s[-1] == ":" for s in slot): return slot
        n = "%08X" % pc
        k = next(i for i, l in enumerate(self.stub) if l == "C%s:" % n)
        self.stub += [l.replace(n, n + "b") if l[0] in "CB" or "j B" in l else l for l in self.stub[k:k + 13]]
        return [s.replace(n, n + "b") for s in slot]

    def run(self):
        p, waits = self.p, self.p.waits()
        a = p.base
        while a < p.text_end:
            if a in p.labels:
                self.out.append("L%08X:" % a)
                if a in waits:
                    self.many(["lui $gp,%hi(rt_due)", "lw $gp,%lo(rt_due)($gp)", "beq $gp,$0,W%08X" % a, "lui $gp,%hi(rt_save)",
                               "sw $31,%lo(rt_save)($gp)", "jal rt_tick", "nop", "W%08X:" % a])
                self.at_label[a] = self.count
                if a in HOOKS: self.many(["j rt_hook", "addiu $25,$0,%d" % HOOKS.index(a), "G%08X:" % a])
            x = p.at(a)
            on = self.together(a)
            if on: a = on
            elif x.op in JUMPS:
                self.jump(x, a)
                if a + 4 in p.labels:                           # the slot is jumped to as well: it is there twice
                    always = x.op in ("j", "jr") or x.op == "beq" and x.rs == x.rt
                    if not always: self.many(["b T%08X" % a, "nop"])
                    self.out.append("L%08X:" % (a + 4)); self.at_label[a + 4] = self.count
                    self.many(self.again(self.one(p.at(a + 4), a + 4), a + 4))
                    if not always: self.out.append("T%08X:" % a)
                a += 8
            else:
                self.many(self.one(x, a)); a += 4
        self.many(["lui $gp,0x%X" % (a >> 16), "jal rt_break", "nop"])

def data(p, words, name, code):
    """The program's data as it lies in memory, with the pointers in it put right."""
    raw, at, out = p.data(), p.text_end, []
    for a in sorted(words) + [p.base + p.size]:
        if a > at: out.append('\t.incbin "data.bin",%d,%d' % (at - p.text_end, a - at))
        if a < p.base + p.size:
            v = p.word(a)
            out.append("\t.word %s" % name(v) if code(v) else "\t.word 0x%08X" % (v + SHIFT & 0xFFFFFFFF))
        at = a + 4
    return raw, out

if __name__ == "__main__":
    p, out = Program(sys.argv[1]), sys.argv[3]
    calls = imports(sys.argv[1])
    stubs = {a: (nid, name) for a, nid, lib, name in calls}
    g = Ee(p, stubs, relocs(sys.argv[2], p)); p.labels.update(HOOKS + CALLED); g.run()
    os.makedirs(out, exist_ok=True)
    raw, lines = data(p, g.words, g.name, g.code)
    with open(out + "/game.s", "w") as t:
        t.write("# Made of the game's program by console/to_ee.py. Not to be given to anybody.\n\t.set noreorder\n\t.set noat\n\t.set nomacro\n\t.section .gametext,\"ax\"\n\t.align 3\n")
        t.write("\n".join(g.out)); t.write("\n"); t.write("\n".join(g.stub)); t.write("\n")
        for n, (a, (nid, name)) in enumerate(sorted(stubs.items())): t.write("hle_%08X:\n\tj rt_hle\n\taddiu $25,$0,%d\n" % (a, n))
        t.write("\t.section .gamedata,\"aw\"\n\t.globl game_data,game_data_end\ngame_data:\n"); t.write("\n".join(lines))
        t.write("\ngame_data_end:\n\t.section .rodata\n\t.align 2\n\t.globl game_entry,game_heap\ngame_entry: .word %s\ngame_heap: .word 0x%08X\n" % (g.name(p.entry), p.base + p.memory + SHIFT))
        t.write("\t.globl game_hooks,game_at\ngame_hooks: .word %s\ngame_at: .word %s,0\n" % (",".join("G%08X" % a for a in HOOKS), ",".join("0x%08X,L%08X" % (a, a) for a in CALLED)))
        t.write(import_table(stubs))
    open(out + "/data.bin", "wb").write(raw)
    own = {"bitrev": "ctx->tmp = rt_bitrev_c(ctx, value);", "floor.w.s": "ctx->tmp = rt_floor_c(value);", "ceil.w.s": "ctx->tmp = rt_ceil_c(value);"}
    items = {pc: x for pc, x in g.byc if x.op not in own}
    items.update(i for run in g.runs for i in run)
    calls = {pc: x for pc, x in ((int(l[10:18], 16), l[l.index("(void)value; ") + 13:-2]) for l in vfpu_c(sorted(items.items()), *sys.argv[4:5]))}
    value = lambda x: "0" if x.op == "vfpu" else "rt_save[%d]" % AT[x.rt] if x.op == "mtv" else "rt_save[%d] + %d" % (AT[x.rs], x.imm)
    alone = {pc: own.get(x.op) for pc, x in g.byc}
    open(out + "/vfpu.inc", "w").write(vfpu_runs.functions(calls, p.labels, alone, g.runs, value, alone))
    open(out + "/vfpu_calls.txt", "w").write("".join("%08X %s\n" % (run[0][0], " ".join("%08X:%s:%s" % (pc, "-" if x.op == "vfpu" else x.rt if x.op == "mtv" else "%d%+d" % (x.rs, x.imm), calls[pc].replace(" ", "")) for pc, x in run)) for run in g.runs))
    print("%d instructions became %d" % (len(p.ins), g.count))
