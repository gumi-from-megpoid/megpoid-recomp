"""The vector unit's instructions of the game's program as plain C, a run of them at a time; for console/to_arm.py and
to_ee.py.

psprecomp has a function for each, which finds out at every call which registers are meant and whether a prefix changes
them. In a program that is all known beforehand. What is common is written out here, and the rest left to psprecomp's
functions. tests/vfpu_runs.py compares the two."""
import re

VS = {"PSP_VU_MOV": "%s", "PSP_VU_NEG": "-(%s)", "PSP_VU_ZERO": "0.0f", "PSP_VU_ONE": "1.0f", "PSP_VU_OCP": "1.0f - (%s)"}
TWO = {"vadd": "+", "vsub": "-", "vmul": "*"}
CONST = ["0.0f", "1.0f", "2.0f", "0.5f", "3.0f", "1.0f / 3.0f", "0.25f", "1.0f / 6.0f"]
KEEP = {"psp_lv_s", "psp_lv_q", "psp_sv_s", "psp_sv_q", "psp_mtv", "psp_mfv", "psp_vimm"}     # leave a prefix for the next

def lanes(vreg, size):
    mtx, col, transpose = vreg >> 2 & 7, vreg & 3, vreg >> 5 & 1
    if size == 1: row, transpose = vreg >> 5 & 3, 0
    elif size == 3: row = vreg >> 6 & 1
    else: row = vreg >> 5 & 2
    return [mtx * 4 + (row + i & 3) * 32 + col if transpose else mtx * 4 + col * 32 + (row + i & 3) for i in range(4)]
def columns(vreg, size): return [lanes((vreg >> 2 & 7) << 2 | c | (vreg >> 5 & 1) << 5, size)[:size] for c in range(size)]

def source(vreg, size, prefix):
    l = lanes(vreg, size)
    if prefix is None: return ["v[%d]" % l[i] for i in range(size)]
    out = []
    for i in range(size):
        sw, ab, k, neg = prefix >> 2 * i & 3, prefix >> 8 + i & 1, prefix >> 12 + i & 1, prefix >> 16 + i & 1
        x = CONST[sw | ab << 2] if k else "v[%d]" % l[sw]
        if ab and not k: x = "fabsf(%s)" % x
        out.append("-(%s)" % x if neg else x)
    return out
def result(vreg, size, prefix, values):
    l, p, first, then = lanes(vreg, size), prefix or 0, [], []
    for i in range(size):
        if p >> 8 + i & 1: continue
        first.append("const float o%d = %s;" % (i, values[i]))
        then.append("v[%d] = %s;" % (l[i], {1: "sat(0.0f, o%d)", 3: "sat(-1.0f, o%d)"}.get(p >> 2 * i & 3, "o%d") % i))
    return "{ %s %s }" % (" ".join(first), " ".join(then))

def statement(text, value, prefix):
    """The C of one instruction: psprecomp's call for it, the value it works on, and the prefixes before it."""
    m = re.match(r"(\w+)\((.*)\);", text)
    if not m: return text.replace("value", value)
    name, args = m[1], [a.strip() for a in m[2].split(",")]
    n = [int(a, 0) if re.match(r"(0x[0-9A-Fa-f]+|\d+)u?$", a) and not a.endswith("u") else int(a[:-1], 0) if re.match(r"(0x[0-9A-Fa-f]+|\d+)u$", a) else None for a in args]
    s, t, d = prefix
    if name in ("psp_lv_q", "psp_sv_q"):
        l = lanes(n[0], 4)
        if l == list(range(l[0], l[0] + 4)) and not l[0] & 3:
            return ("QUAD(v + %d, %s);" % (l[0], value)) if name == "psp_lv_q" else "QUAD(%s, v + %d);" % (value, l[0])
        return "{ float *p = (float *)(uintptr_t)((%s) & ~(uintptr_t)15); %s }" % (value, " ".join(("v[%d] = p[%d];" if name == "psp_lv_q" else "p[%d] = v[%d];") % ((l[i], i) if name == "psp_lv_q" else (i, l[i])) for i in range(4)))
    if name == "psp_lv_s": return "v[%d] = *(const float *)(uintptr_t)(%s);" % (lanes(n[0], 1)[0], value)
    if name == "psp_sv_s": return "*(float *)(uintptr_t)(%s) = v[%d];" % (value, lanes(n[0], 1)[0])
    if name == "psp_mtv" and n[0] < 0x80: return "((bits *)v)[%d] = %s;" % (lanes(n[0], 1)[0], value)
    op = name[4:]
    if op == "vunary" and args[0] in VS:
        return result(n[1], n[3], d, [VS[args[0]] % x if "%s" in VS[args[0]] else VS[args[0]] for x in source(n[2], n[3], s)])
    if op in TWO: return result(n[0], n[3], d, ["%s %s %s" % (a, TWO[op], b) for a, b in zip(source(n[1], n[3], s), source(n[2], n[3], t))])
    if op == "vscl":
        k = source(n[2], 1, t)[0]
        return result(n[0], n[3], d, ["%s * %s" % (a, k) for a in source(n[1], n[3], s)])
    if op == "vdot": return result(n[0], 1, d, [" + ".join("%s * %s" % (a, b) for a, b in zip(source(n[1], n[3], s), source(n[2], n[3], t)))])
    if op == "vidt": return result(n[0], n[1], d, ["1.0f" if i == n[0] & (1 if n[1] == 2 else 3) else "0.0f" for i in range(n[1])])
    if op in ("vmidt", "vmmov", "vtfm", "vmmul") and (s, t, d) == (None, None, None):
        if op == "vmidt": return " ".join("v[%d] = %s;" % (x, "1.0f" if c == r else "0.0f") for c, col in enumerate(columns(n[0], n[1])) for r, x in enumerate(col))
        if op == "vmmov":
            to, of = sum(columns(n[0], n[2]), []), sum(columns(n[1], n[2]), [])
            if not set(to) & set(of): return " ".join("v[%d] = v[%d];" % p for p in zip(to, of))
        if op == "vtfm":
            c, x = columns(n[1] ^ 32, n[3]), lanes(n[2], n[3])       # its first operand is taken transposed: src/host/vtfm.c
            return result(n[0], n[3], None, [" + ".join("v[%d] * v[%d]" % (c[k][r], x[k]) for k in range(n[3])) for r in range(n[3])])
        if op == "vmmul" and n[3] == 4 and n[0] & 32 and not n[1] & 32 and n[2] & 32 and len({x >> 2 & 7 for x in n[:3]}) == 3:
            return "product(v + %d, v + %d, v + %d);" % tuple((x >> 2 & 7) * 4 for x in (n[0], n[2], n[1]))
    if name in KEEP: return text.replace("value", value)
    return "".join("psp_vfpu_set_prefix(%d, 0x%06Xu); " % (i, p) for i, p in enumerate(prefix) if p is not None) + text.replace("value", value)

def prefixes(texts, labels):
    """What is before each instruction: {address: (s, t, d)}. Nothing may jump in between a prefix and what it is for."""
    at, now, out = None, [None] * 3, {}
    for pc in sorted(texts):
        m = re.match(r"psp_vfpu_set_prefix\((\d), (0x[0-9A-F]+)u\);", texts[pc])
        if any(p is not None for p in now): assert not any(a in labels for a in range(at + 4, pc + 4, 4)), "%08X" % pc
        out[pc] = tuple(now)
        if m: now[int(m[1])] = int(m[2], 16); at = pc
        elif re.match(r"\w+\(", texts[pc]) and re.match(r"\w+", texts[pc])[0] not in KEEP: now = [None] * 3
    return out

def functions(texts, labels, alone, runs, value, own={}, address="value"):
    """vfpu.inc: a function for each of the instructions `alone`, whose value is handed over (`address`: when it is one), and one for each run,
    where value(instruction) is the C for it. `own`: what stands for an instruction that is none of the vector unit's."""
    before = prefixes(texts, labels)
    out = [HEAD, "#define V float *const v = ctx->v; (void)v"]
    for pc in sorted(alone):
        out.append("void vfpu_%08X(psp_cpu_state *ctx, uint32_t value) { V; (void)value; %s }" % (pc, own.get(pc) or statement(texts[pc], address if re.match("psp_[ls]v_", texts[pc]) else "value", before[pc])))
    for run in runs:
        out.append("void vrun_%08X(psp_cpu_state *ctx, uint32_t value) {\n    V; (void)value;" % run[0][0])
        out += ["    " + statement(texts[pc], value(x), before[pc]) for pc, x in run if not texts[pc].startswith("psp_vfpu_set_prefix")]
        out.append("}")
    return "\n".join(out) + "\n"

def whole(name, body):
    """A routine that is nothing but a run, as a function of its own that takes the program's $a0-$a3 and leaves the vector unit's
    registers alone: they are plain variables in it. `body`: what functions() made for the run, but with a0-a3 for the program's
    registers. None if something in it is left to psprecomp's functions."""
    if "psp_" in body: return None
    cell = lambda x: re.sub(r"\(\((a\d) \+ (\d+)\) & 0x3FFFFFFFu\)", lambda m: "AT(%s, %d)" % (m[1], int(m[2]) // 4), x)
    body = cell(body)
    body = re.sub(r"QUAD\(v \+ (\d+), AT\((a\d), (\d+)\)\);", lambda m: " ".join("v[%d] = AT(%s, %d);" % (int(m[1]) + i, m[2], int(m[3]) + i) for i in range(4)), body)
    body = re.sub(r"QUAD\(AT\((a\d), (\d+)\), v \+ (\d+)\);", lambda m: " ".join("AT(%s, %d) = v[%d];" % (m[1], int(m[2]) + i, int(m[3]) + i) for i in range(4)), body)
    body = re.sub(r"\*\((?:const )?float \*\)\(uintptr_t\)\((AT\(a\d, \d+\))\)", r"\1", body)
    body = re.sub(r"\{ float \*p = \(float \*\)\(uintptr_t\)\(\(AT\((a\d), (\d+)\)\) & ~\(uintptr_t\)15\); (.*?) \}",
                  lambda m: re.sub(r"\bp\[(\d)\]", lambda k: "AT(%s, %d)" % (m[1], int(m[2]) + int(k[1])), m[3]), body)
    def product(m):
        d, a, b = int(m[1]), int(m[2]), int(m[3])
        return " ".join("v[%d] = %s;" % (d + c * 32 + r, " + ".join("v[%d] * v[%d]" % (a + k * 32 + r, b + c * 32 + k) for k in range(4))) for c in range(4) for r in range(4))
    body = re.sub(r"product\(v \+ (\d+), v \+ (\d+), v \+ (\d+)\);", product, body)
    body = re.sub(r"\(\(bits \*\)v\)\[(\d+)\] = (a\d);", r"v[\1] = as_float(\2);", body)
    body = re.sub(r"\bv\[(\d+)\]", r"v\1", body)
    if re.search(r"\bv\b|ctx|QUAD|value", body): return None
    # what is read before it was written would have come from the routine before
    seen = set()
    for m in re.finditer(r"\bv(\d+)\b( = )?", body):
        if m[2]: seen.add(m[1])
        else: assert m[1] in seen, "%s reads v%s, which it was not given" % (name, m[1])
    used = sorted({int(m) for m in re.findall(r"\bv(\d+)\b", body)})
    return "void %s(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {\n    float %s;\n    float *const p0 = PLACE(a0), *const p1 = PLACE(a1), *const p2 = PLACE(a2), *const p3 = PLACE(a3);\n    (void)p0; (void)p1; (void)p2; (void)p3;\n%s\n}" % (name, ", ".join("v%d" % i for i in used), body)
WHOLE = """
#ifndef PLACE
#define PLACE(a) ((float *)(uintptr_t)((a) & 0x3FFFFFFFu))
#endif
#define AT(a, i) AT_##a(i)
#define AT_a0(i) p0[i]
#define AT_a1(i) p1[i]
#define AT_a2(i) p2[i]
#define AT_a3(i) p3[i]
static inline float as_float(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
"""

HEAD = """/* Made by console/vfpu_runs.py. */
#include <math.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t __attribute__((may_alias)) bits;
static inline float sat(float low, float x) { return x < low ? low : x > 1.0f ? 1.0f : x; }
#ifdef _EE
extern uint32_t rt_save[];                /* the program's registers: console/ee/bridge.s */
typedef unsigned int quad __attribute__((mode(TI), may_alias));
#define QUAD(to, of) (*(quad *)(uintptr_t)(to) = *(const quad *)(uintptr_t)(of))
/* Three matrices by columns: d = a * b. Vector unit 0 does it. */
static inline void product(float *d, const float *a, const float *b) {
    __asm__ volatile(
        "lqc2 $vf1, 0(%1)\\n lqc2 $vf2, 128(%1)\\n lqc2 $vf3, 256(%1)\\n lqc2 $vf4, 384(%1)\\n"
        "lqc2 $vf5, 0(%2)\\n lqc2 $vf6, 128(%2)\\n lqc2 $vf7, 256(%2)\\n lqc2 $vf8, 384(%2)\\n"
#define COLUMN(o, i) "vmulax.xyzw $ACC, $vf1, $vf" i "x\\n vmadday.xyzw $ACC, $vf2, $vf" i "y\\n vmaddaz.xyzw $ACC, $vf3, $vf" i "z\\n vmaddw.xyzw $vf" o ", $vf4, $vf" i "w\\n"
        COLUMN("9", "5") COLUMN("10", "6") COLUMN("11", "7") COLUMN("12", "8")
        "sqc2 $vf9, 0(%0)\\n sqc2 $vf10, 128(%0)\\n sqc2 $vf11, 256(%0)\\n sqc2 $vf12, 384(%0)\\n" : : "r"(d), "r"(a), "r"(b) : "memory");
}
#else
#define QUAD(to, of) memcpy(__builtin_assume_aligned((void *)((uintptr_t)(to) & ~(uintptr_t)15), 16), __builtin_assume_aligned((const void *)((uintptr_t)(of) & ~(uintptr_t)15), 16), 16)
static inline void product(float *d, const float *a, const float *b) {
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) d[c * 32 + r] = a[r] * b[c * 32] + a[32 + r] * b[c * 32 + 1] + a[64 + r] * b[c * 32 + 2] + a[96 + r] * b[c * 32 + 3];
}
#endif
"""
