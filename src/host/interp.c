/* See interp.h. */
#define PSPRECOMP_FAST_MEMORY
#include <psprecomp/dispatch.h>
#include <psprecomp/recomp_rt.h>
#include "interp.h"
#include "generated.h"
#include "hooks.h"
#include "../port/port.h"
#include "../../third_party/psprecomp/tools/allegrexrecomp/decode.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* An instruction as it is followed: registers, or numbers, and a constant or the place to go on at. */
typedef struct { uint8_t op, a, b, c; union { int32_t i; uint32_t u; float f; }; } step;

#define BACK 0x0BADC0DCu        /* what a routine the host calls returns to */
#define SCRATCH 34              /* psp_cpu.pc, which nothing else uses, as a register */
_Static_assert(offsetof(psp_cpu_state, pc) == SCRATCH * 4, "pc comes after hi and lo");

static step *g_step;
static uint32_t *g_at, g_base, g_words;     /* for each word of the program, where its steps are */
static uint32_t g_count, g_room;

static void missed(uint32_t address);

typedef int (*hook)(void);
static const struct { uint32_t at; hook call; } HOOK[] = {
#define X(at, name) { at, name },
    HOOKS(X)
#undef X
};

/* ---- memory: RAM without a call, the rest by psprecomp ---- */

#define RAM(at, size) (((at) & PSP_ADDR_MASK) - PSP_RAM_BASE <= PSP_RAM_SIZE - (size))
#define PLACE(at) (ram + (((at) & PSP_ADDR_MASK) - PSP_RAM_BASE))
#define LOAD(type, at, slow) ({ const uint32_t where_ = (at); type got_; \
    if (__builtin_expect(RAM(where_, sizeof got_), 1)) memcpy(&got_, PLACE(where_), sizeof got_); else got_ = (type)slow(where_); got_; })
#define STORE(type, at, what, slow) do { const uint32_t where_ = (at); const type put_ = (type)(what); \
    if (__builtin_expect(RAM(where_, sizeof put_), 1)) memcpy(PLACE(where_), &put_, sizeof put_); else slow(where_, put_); } while (0)

/* ---- what there is ---- */

#define Ra R[s->a]
#define Rb R[s->b]
#define Rc R[s->c]
#define Fa psp_cpu.f[s->a]
#define Fb psp_cpu.f[s->b]
#define Fc psp_cpu.f[s->c]
#define V3(name) name(s->a, s->b, s->c, s->i)

#define SIMPLE(X) \
    X(NOP, ) X(LI, Ra = s->u) X(MOVE, Ra = Rb) \
    X(ADD, Ra = Rb + Rc) X(SUB, Ra = Rb - Rc) X(AND, Ra = Rb & Rc) X(OR, Ra = Rb | Rc) X(XOR, Ra = Rb ^ Rc) X(NOR, Ra = ~(Rb | Rc)) \
    X(SLT, Ra = psp_slt(Rb, Rc)) X(SLTU, Ra = Rb < Rc) X(MAX, Ra = psp_max(Rb, Rc)) X(MIN, Ra = psp_min(Rb, Rc)) \
    X(MOVZ, if (!Rc) Ra = Rb) X(MOVN, if (Rc) Ra = Rb) \
    X(ADDI, Ra = Rb + s->u) X(SLTI, Ra = (int32_t)Rb < s->i) X(SLTIU, Ra = Rb < s->u) \
    X(ANDI, Ra = Rb & s->u) X(ORI, Ra = Rb | s->u) X(XORI, Ra = Rb ^ s->u) \
    X(SLL, Ra = Rb << s->u) X(SRL, Ra = Rb >> s->u) X(SRA, Ra = (uint32_t)((int32_t)Rb >> s->u)) X(ROTR, Ra = psp_rotr(Rb, s->u)) \
    X(SLLV, Ra = Rb << (Rc & 31)) X(SRLV, Ra = Rb >> (Rc & 31)) X(SRAV, Ra = (uint32_t)((int32_t)Rb >> (Rc & 31))) X(ROTRV, Ra = psp_rotr(Rb, Rc)) \
    X(CLZ, Ra = Rb ? (uint32_t)__builtin_clz(Rb) : 32) X(CLO, Ra = ~Rb ? (uint32_t)__builtin_clz(~Rb) : 32) \
    X(SEB, Ra = psp_seb(Rb)) X(SEH, Ra = psp_seh(Rb)) X(WSBH, Ra = psp_wsbh(Rb)) X(WSBW, Ra = psp_wsbw(Rb)) X(BITREV, Ra = psp_bitrev(Rb)) \
    X(EXT, Ra = Rb >> s->c & s->u) X(INS, Ra = (Ra & ~s->u) | (Rb << s->c & s->u)) \
    X(MULT, psp_mult(Ra, Rb)) X(MULTU, psp_multu(Ra, Rb)) X(DIV, psp_div(Ra, Rb)) X(DIVU, psp_divu(Ra, Rb)) \
    X(MADD, psp_madd(Ra, Rb)) X(MADDU, psp_maddu(Ra, Rb)) X(MSUB, psp_msub(Ra, Rb)) X(MSUBU, psp_msubu(Ra, Rb)) \
    X(LB, Ra = (uint32_t)(int32_t)LOAD(int8_t, Rb + s->u, psp_read8)) X(LBU, Ra = LOAD(uint8_t, Rb + s->u, psp_read8)) \
    X(LH, Ra = (uint32_t)(int32_t)LOAD(int16_t, Rb + s->u, psp_read16)) X(LHU, Ra = LOAD(uint16_t, Rb + s->u, psp_read16)) \
    X(LW, Ra = LOAD(uint32_t, Rb + s->u, psp_read32)) X(LWL, Ra = psp_lwl(Ra, Rb + s->u)) X(LWR, Ra = psp_lwr(Ra, Rb + s->u)) \
    X(SB, STORE(uint8_t, Rb + s->u, Ra, psp_write8)) X(SH, STORE(uint16_t, Rb + s->u, Ra, psp_write16)) X(SW, STORE(uint32_t, Rb + s->u, Ra, psp_write32)) \
    X(SWL, psp_swl(Ra, Rb + s->u)) X(SWR, psp_swr(Ra, Rb + s->u)) \
    X(MTC1, Fa = psp_bits_to_f32(Rb)) X(MFC1, Ra = psp_f32_to_bits(Fb)) X(CTC1, psp_cpu.fcr31 = Ra) X(CFC1, Ra = psp_cpu.fcr31) \
    X(LWC1, Fa = LOAD(float, Rb + s->u, psp_read_f32)) X(SWC1, STORE(float, Rb + s->u, Fa, psp_write_f32)) \
    X(ADD_S, Fa = Fb + Fc) X(SUB_S, Fa = Fb - Fc) X(MUL_S, Fa = Fb * Fc) X(DIV_S, Fa = Fb / Fc) X(MOV_S, Fa = Fb) X(NEG_S, Fa = -Fb) \
    X(ABS_S, Fa = psp_fabs(Fb)) X(SQRT_S, Fa = psp_fsqrt(Fb)) \
    X(CVT_S_W, Fa = (float)(int32_t)psp_f32_to_bits(Fb)) X(CVT_W_S, Fa = psp_bits_to_f32((uint32_t)(int32_t)Fb)) \
    X(ROUND, Fa = fix_to_word(nearbyintf(Fb))) X(CEIL, Fa = fix_to_word(ceilf(Fb))) X(FLOOR, Fa = fix_to_word(floorf(Fb))) \
    X(C_COND, psp_fpu_set_cond(psp_fcmp(s->c, Fa, Fb))) X(C_EQ, psp_fpu_set_cond(Fa == Fb)) X(C_LT, psp_fpu_set_cond(Fa < Fb)) X(C_LE, psp_fpu_set_cond(Fa <= Fb)) \
    X(FCC, Ra = (uint32_t)psp_fpu_cond()) X(VCC, Ra = psp_cpu.vfpu_cc >> s->c & 1) \
    X(LV_S, psp_lv_s(s->a, Rb + s->u)) X(LV_Q, psp_lv_q(s->a, Rb + s->u)) X(SV_S, psp_sv_s(s->a, Rb + s->u)) X(SV_Q, psp_sv_q(s->a, Rb + s->u)) \
    X(MFV, Ra = psp_mfv(s->b)) X(MTV, psp_mtv(s->b, Ra)) X(PREFIX, psp_vfpu_set_prefix(s->a, s->u)) \
    X(VADD, V3(psp_vadd)) X(VSUB, V3(psp_vsub)) X(VMUL, V3(psp_vmul)) X(VDIV, V3(psp_vdiv)) X(VMIN, V3(psp_vmin)) X(VMAX, V3(psp_vmax)) \
    X(VDOT, V3(psp_vdot)) X(VSCL, V3(psp_vscl)) X(VCMP, V3(psp_vcmp)) X(VSGE, V3(psp_vsge)) X(VSLT, V3(psp_vslt)) X(VSCMP, V3(psp_vscmp)) \
    X(VHDP, V3(psp_vhdp)) X(VCRS, V3(psp_vcrs)) X(VCRSP, V3(psp_vcrsp)) X(VDET, V3(psp_vdet)) X(VROT, V3(psp_vrot)) \
    X(VMMUL, V3(psp_vmmul)) X(VTFM, V3(psp_vtfm)) X(VMSCL, V3(psp_vmscl)) \
    X(VCMOV, psp_vcmov(s->a, s->b, s->c & 7, s->c >> 3, s->i)) X(VPACK, psp_vpack(s->c, s->a, s->b, s->i)) \
    X(VUNARY, psp_vunary(s->c, s->a, s->b, s->i)) X(VCVT, psp_vcvt(s->c, s->a, s->b, s->i & 7, s->i >> 3)) \
    X(VIDT, psp_vidt(s->a, s->i)) X(VCST, psp_vcst(s->a, s->b, s->i)) X(VIMM, psp_vimm(s->a, s->f)) \
    X(VMIDT, psp_vmidt(s->a, s->i)) X(VMZERO, psp_vmzero(s->a, s->i)) X(VMONE, psp_vmone(s->a, s->i)) X(VMMOV, psp_vmmov(s->a, s->b, s->i)) \
    X(FIRMWARE, psp_hle_call(s->u)) X(SYSCALL, psp_syscall(s->u)) X(UNKNOWN, psp_unimplemented(s->u, "an instruction"))

#define BRANCHES(X) \
    X(BEQ, Ra == Rb) X(BNE, Ra != Rb) X(BEQZ, !Ra) X(BNEZ, Ra) X(BLEZ, (int32_t)Ra <= 0) X(BGTZ, (int32_t)Ra > 0) X(BLTZ, (int32_t)Ra < 0) X(BGEZ, (int32_t)Ra >= 0) \
    X(BC1T, psp_fpu_cond()) X(BC1F, !psp_fpu_cond()) X(BVT, psp_cpu.vfpu_cc >> s->c & 1) X(BVF, !(psp_cpu.vfpu_cc >> s->c & 1))

#define OTHERS(X) X(J, ) X(JAL, ) X(JR, ) X(JALR, ) X(HOOKED, )

enum {
#define X(name, does) O_##name,
    SIMPLE(X) BRANCHES(X) OTHERS(X)
#undef X
    O_COUNT
};
_Static_assert(O_COUNT <= 256, "an op is a byte");

/* Follows the program from `address` until it returns to the host. The host's thread is the game's, as with C. */
static void follow(uint32_t address) {
    static const void *const DO[O_COUNT] = {
#define X(name, does) &&do_##name,
        SIMPLE(X) BRANCHES(X) OTHERS(X)
#undef X
    };
    uint32_t *const R = psp_cpu.r;
    uint8_t *const ram = psp_mem.ram;
    const step *const all = g_step, *s;
#define NEXT goto *DO[s->op]
#define JUMP(to) do { const uint32_t to_ = (to); const uint32_t word_ = (to_ - g_base) >> 2; \
        if (__builtin_expect(word_ >= g_words || to_ & 3, 0)) { if (to_ == BACK) return; address = to_; goto nowhere; } \
        s = all + g_at[word_]; } while (0)
    JUMP(address);
    NEXT;
#define X(name, does) do_##name: { does; } s++; NEXT;
    SIMPLE(X)
#undef X
#define X(name, when) do_##name: if (when) { s = all + s->u; if (__builtin_expect(preempt_due, 0)) preempt(); } else s++; NEXT;
    BRANCHES(X)
#undef X
do_J:
    s = all + s->u;
    if (__builtin_expect(preempt_due, 0)) preempt();
    NEXT;
do_JAL:         /* the step after it holds where it returns to */
    R[31] = s[1].u;
    s = all + s->u;
    NEXT;
do_JR: {
    const uint32_t to = Ra;
    JUMP(to);
    if (__builtin_expect(preempt_due, 0)) preempt();
    NEXT;
}
do_JALR: {
    const uint32_t to = Ra;
    if (s->b) Rb = s->u;
    JUMP(to);
    NEXT;
}
do_HOOKED:
    if (HOOK[s->u].call()) JUMP(R[31]); else s++;
    NEXT;
nowhere:
    missed(address);
}

/* ---- between the host and the game ---- */

static uint32_t g_routines;
static int g_following;             /* or the game's code is a library */

/* psprecomp's own, under the names CMakeLists.txt gives them here. */
void recompiled_dispatch(uint32_t address);
void recompiled_call(uint32_t address);
psp_fn_t recompiled_lookup(uint32_t address);
uint32_t recompiled_count(void);

/* It knows no routine then, so it reports this one as missing. */
static void missed(uint32_t address) { recompiled_dispatch(address); }

void psp_dispatch(uint32_t address) {
    if (!g_following) { recompiled_dispatch(address); return; }
    const uint32_t was = psp_cpu.r[31];
    psp_cpu.r[31] = BACK;
    follow(address);
    psp_cpu.r[31] = was;
}

void psp_call_from_host(uint32_t address) {
    if (g_following) psp_dispatch(address); else recompiled_call(address);
}

psp_fn_t psp_lookup(uint32_t address) {
    if (!g_following) return recompiled_lookup(address);
    return (address - g_base) >> 2 < g_words && !(address & 3) ? (psp_fn_t)missed : NULL;     /* asked for whether it is there */
}

uint32_t psp_dispatch_count(void) { return g_following ? g_routines : recompiled_count(); }

/* ---- putting the program into that form ---- */

static void put(int op, unsigned a, unsigned b, unsigned c, uint32_t u) {
    if (g_count == g_room) {
        g_room = g_room ? g_room * 2 : 1u << 20;
        step *more = realloc(g_step, g_room * sizeof *more);
        if (!more) abort();
        g_step = more;
    }
    g_step[g_count++] = (step){ (uint8_t)op, (uint8_t)a, (uint8_t)b, (uint8_t)c, { .u = u } };
}

static float half_to_float(uint32_t h) {
    const uint32_t sign = (h >> 15) << 31, e = h >> 10 & 31, m = h & 0x3FF;
    return psp_bits_to_f32(!e ? sign | (m ? (127 - 15 + 1) << 23 | m << 13 : 0) : e == 31 ? sign | 0x7F800000u | m << 13 : sign | (e + 127 - 15) << 23 | m << 13);
}

/* The register of the first 32 an instruction changes, 0 if none. */
static unsigned changes(const a_insn *x) {
    switch (x->op) {
    case A_ADD: case A_ADDU: case A_SUB: case A_SUBU: case A_AND: case A_OR: case A_XOR: case A_NOR: case A_SLT: case A_SLTU: case A_MAX: case A_MIN:
    case A_MOVZ: case A_MOVN: case A_SLL: case A_SRL: case A_SRA: case A_ROTR: case A_SLLV: case A_SRLV: case A_SRAV: case A_ROTRV: case A_CLZ: case A_CLO:
    case A_SEB: case A_SEH: case A_WSBH: case A_WSBW: case A_BITREV: case A_MFHI: case A_MFLO: return x->rd;
    case A_ADDI: case A_ADDIU: case A_SLTI: case A_SLTIU: case A_ANDI: case A_ORI: case A_XORI: case A_LUI: case A_EXT: case A_INS:
    case A_LB: case A_LBU: case A_LH: case A_LHU: case A_LW: case A_LL: case A_LWL: case A_LWR: case A_SC: case A_MFC1: case A_CFC1:
    case A_MFC0: case A_CFC0: case A_MFIC: case A_MFV: return x->rt;
    default: return 0;
    }
}

/* Anything but a jump. The names on the left are psprecomp's, and what each does stands in its emit.c. */
static void put_simple(const a_insn *x) {
    const unsigned d = x->rd, s = x->rs, t = x->rt;
    const uint32_t i = (uint32_t)x->imm;
#define RD(name, ...) if (d) put(O_##name, d, __VA_ARGS__); return
#define RT(name, ...) if (t) put(O_##name, t, __VA_ARGS__); return
    switch (x->op) {
    case A_NOP: case A_CACHE: case A_PREF: case A_SYNC: case A_VNOP: case A_MTC0: case A_CTC0: case A_MTIC: return;
    case A_ADD: case A_ADDU: if (!s || !t) { RD(MOVE, s | t, 0, 0); } RD(ADD, s, t, 0);
    case A_SUB: case A_SUBU: RD(SUB, s, t, 0);
    case A_AND: RD(AND, s, t, 0);
    case A_OR: if (!s || !t) { RD(MOVE, s | t, 0, 0); } RD(OR, s, t, 0);
    case A_XOR: RD(XOR, s, t, 0);
    case A_NOR: RD(NOR, s, t, 0);
    case A_SLT: RD(SLT, s, t, 0);
    case A_SLTU: RD(SLTU, s, t, 0);
    case A_MAX: RD(MAX, s, t, 0);
    case A_MIN: RD(MIN, s, t, 0);
    case A_MOVZ: RD(MOVZ, s, t, 0);
    case A_MOVN: RD(MOVN, s, t, 0);
    case A_ADDI: case A_ADDIU: if (!s) { RT(LI, 0, 0, i); } RT(ADDI, s, 0, i);
    case A_SLTI: RT(SLTI, s, 0, i);
    case A_SLTIU: RT(SLTIU, s, 0, i);
    case A_ANDI: RT(ANDI, s, 0, i);
    case A_ORI: if (!s) { RT(LI, 0, 0, i); } RT(ORI, s, 0, i);
    case A_XORI: RT(XORI, s, 0, i);
    case A_LUI: RT(LI, 0, 0, i << 16);
    case A_SLL: RD(SLL, t, 0, x->sa);
    case A_SRL: RD(SRL, t, 0, x->sa);
    case A_SRA: RD(SRA, t, 0, x->sa);
    case A_ROTR: RD(ROTR, t, 0, x->sa);
    case A_SLLV: RD(SLLV, t, s, 0);
    case A_SRLV: RD(SRLV, t, s, 0);
    case A_SRAV: RD(SRAV, t, s, 0);
    case A_ROTRV: RD(ROTRV, t, s, 0);
    case A_CLZ: RD(CLZ, s, 0, 0);
    case A_CLO: RD(CLO, s, 0, 0);
    case A_SEB: RD(SEB, t, 0, 0);
    case A_SEH: RD(SEH, t, 0, 0);
    case A_WSBH: RD(WSBH, t, 0, 0);
    case A_WSBW: RD(WSBW, t, 0, 0);
    case A_BITREV: RD(BITREV, t, 0, 0);
    case A_EXT: { const unsigned n = d + 1; RT(EXT, s, x->sa, n >= 32 ? ~0u : (1u << n) - 1); }
    case A_INS: { const unsigned n = d - x->sa + 1u; if (!n || n > 32) return; RT(INS, s, x->sa, n == 32 ? ~0u : ((1u << n) - 1) << x->sa); }
    case A_MULT: put(O_MULT, s, t, 0, 0); return;
    case A_MULTU: put(O_MULTU, s, t, 0, 0); return;
    case A_DIV: put(O_DIV, s, t, 0, 0); return;
    case A_DIVU: put(O_DIVU, s, t, 0, 0); return;
    case A_MADD: put(O_MADD, s, t, 0, 0); return;
    case A_MADDU: put(O_MADDU, s, t, 0, 0); return;
    case A_MSUB: put(O_MSUB, s, t, 0, 0); return;
    case A_MSUBU: put(O_MSUBU, s, t, 0, 0); return;
    case A_MFHI: RD(MOVE, 32, 0, 0);            /* hi and lo come after the registers */
    case A_MFLO: RD(MOVE, 33, 0, 0);
    case A_MTHI: put(O_MOVE, 32, s, 0, 0); return;
    case A_MTLO: put(O_MOVE, 33, s, 0, 0); return;
    case A_LB: RT(LB, s, 0, i);
    case A_LBU: RT(LBU, s, 0, i);
    case A_LH: RT(LH, s, 0, i);
    case A_LHU: RT(LHU, s, 0, i);
    case A_LW: case A_LL: RT(LW, s, 0, i);
    case A_LWL: RT(LWL, s, 0, i);
    case A_LWR: RT(LWR, s, 0, i);
    case A_SB: put(O_SB, t, s, 0, i); return;
    case A_SH: put(O_SH, t, s, 0, i); return;
    case A_SW: put(O_SW, t, s, 0, i); return;
    case A_SWL: put(O_SWL, t, s, 0, i); return;
    case A_SWR: put(O_SWR, t, s, 0, i); return;
    case A_SC: put(O_SW, t, s, 0, i); RT(LI, 0, 0, 1);
    case A_MTC1: put(O_MTC1, x->fs, t, 0, 0); return;
    case A_MFC1: RT(MFC1, x->fs, 0, 0);
    case A_CTC1: put(O_CTC1, t, 0, 0, 0); return;
    case A_CFC1: RT(CFC1, 0, 0, 0);
    case A_LWC1: put(O_LWC1, x->ft, s, 0, i); return;
    case A_SWC1: put(O_SWC1, x->ft, s, 0, i); return;
    case A_ADD_S: put(O_ADD_S, x->fd, x->fs, x->ft, 0); return;
    case A_SUB_S: put(O_SUB_S, x->fd, x->fs, x->ft, 0); return;
    case A_MUL_S: put(O_MUL_S, x->fd, x->fs, x->ft, 0); return;
    case A_DIV_S: put(O_DIV_S, x->fd, x->fs, x->ft, 0); return;
    case A_MOV_S: put(O_MOV_S, x->fd, x->fs, 0, 0); return;
    case A_NEG_S: put(O_NEG_S, x->fd, x->fs, 0, 0); return;
    case A_ABS_S: put(O_ABS_S, x->fd, x->fs, 0, 0); return;
    case A_SQRT_S: put(O_SQRT_S, x->fd, x->fs, 0, 0); return;
    case A_CVT_S_W: put(O_CVT_S_W, x->fd, x->fs, 0, 0); return;
    case A_CVT_W_S: case A_TRUNC_W_S: put(O_CVT_W_S, x->fd, x->fs, 0, 0); return;
    case A_ROUND_W_S: put(O_ROUND, x->fd, x->fs, 0, 0); return;
    case A_CEIL_W_S: put(O_CEIL, x->fd, x->fs, 0, 0); return;
    case A_FLOOR_W_S: put(O_FLOOR, x->fd, x->fs, 0, 0); return;
    case A_C_COND_S: {
        const unsigned k = x->fcond & 7;
        put(k == 2 ? O_C_EQ : k == 4 ? O_C_LT : k == 6 ? O_C_LE : O_C_COND, x->fs, x->ft, x->fcond, 0);
        return;
    }
    case A_MFC0: case A_CFC0: case A_MFIC: RT(LI, 0, 0, 0);
    case A_LV_S: put(O_LV_S, x->vt, s, 0, i & ~3u); return;
    case A_LV_Q: put(O_LV_Q, x->vt, s, 0, i & ~3u); return;
    case A_SV_S: put(O_SV_S, x->vt, s, 0, i & ~3u); return;
    case A_SV_Q: put(O_SV_Q, x->vt, s, 0, i & ~3u); return;
#define THREE(name) case A_##name: put(O_##name, x->vd, x->vs, x->vt, x->vsize); return;
    THREE(VADD) THREE(VSUB) THREE(VMUL) THREE(VDIV) THREE(VMIN) THREE(VMAX) THREE(VDOT) THREE(VSCL) THREE(VSGE) THREE(VSLT) THREE(VSCMP)
    THREE(VHDP) THREE(VCRS) THREE(VCRSP) THREE(VDET) THREE(VMMUL) THREE(VMSCL)
    case A_VCMP: put(O_VCMP, x->vd & 15, x->vs, x->vt, x->vsize); return;
    case A_VTFM2: case A_VTFM3: case A_VTFM4: put(O_VTFM, x->vd, x->vs, x->vt, x->vsize); return;
    case A_VROT: put(O_VROT, x->vd, x->vs, x->raw >> 16 & 31, x->vsize); return;
    case A_VCMOV: put(O_VCMOV, x->vd, x->vs, (x->raw >> 16 & 7) | (x->raw >> 19 & 1) << 3, x->vsize); return;
    case A_VI2UC: case A_VI2C: case A_VI2US: case A_VI2S: case A_VUC2I: case A_VC2I: case A_VUS2I: case A_VS2I:
        put(O_VPACK, x->vd, x->vs, (unsigned)(x->op - A_VI2UC), x->vsize); return;
#define ONE(name) case A_V##name: put(O_VUNARY, x->vd, x->vs, PSP_VU_##name, x->vsize); return;
    ONE(MOV) ONE(ABS) ONE(NEG) ONE(ZERO) ONE(ONE) ONE(RCP) ONE(RSQ) ONE(SQRT) ONE(SIN) ONE(COS) ONE(EXP2) ONE(LOG2) ONE(SAT0) ONE(SAT1)
    ONE(NRCP) ONE(NSIN) ONE(ASIN) ONE(OCP) ONE(SGN) ONE(REXP2)
#define CONVERT(name) case A_V##name: put(O_VCVT, x->vd, x->vs, PSP_VU_##name, x->vsize | (uint32_t)t << 3); return;
    CONVERT(F2IN) CONVERT(F2IZ) CONVERT(F2IU) CONVERT(F2ID) CONVERT(I2F)
    case A_VIDT: put(O_VIDT, x->vd, 0, 0, x->vsize); return;
    case A_VCST: put(O_VCST, x->vd, x->raw >> 16 & 31, 0, x->vsize); return;
    case A_VIIM: put(O_VIMM, x->vd, 0, 0, psp_f32_to_bits((float)x->imm)); return;
    case A_VFIM: put(O_VIMM, x->vd, 0, 0, psp_f32_to_bits(half_to_float(i & 0xFFFF))); return;
    case A_VMIDT: put(O_VMIDT, x->vd, 0, 0, x->vsize); return;
    case A_VMZERO: put(O_VMZERO, x->vd, 0, 0, x->vsize); return;
    case A_VMONE: put(O_VMONE, x->vd, 0, 0, x->vsize); return;
    case A_VMMOV: put(O_VMMOV, x->vd, x->vs, 0, x->vsize); return;
    case A_VPFXS: put(O_PREFIX, 0, 0, 0, x->raw & 0xFFFFFF); return;
    case A_VPFXT: put(O_PREFIX, 1, 0, 0, x->raw & 0xFFFFFF); return;
    case A_VPFXD: put(O_PREFIX, 2, 0, 0, x->raw & 0xFFFFFF); return;
    case A_MFV: RT(MFV, x->raw & 255, 0, 0);
    case A_MTV: put(O_MTV, t, x->raw & 255, 0, 0); return;
    case A_SYSCALL: put(O_SYSCALL, 0, 0, 0, x->raw >> 6 & 0xFFFFF); return;
    default: put(O_UNKNOWN, 0, 0, 0, x->addr); return;
    }
}

static int is_jump(const a_insn *x) {
    return x->is_branch || x->is_jump || x->is_call || x->is_indirect;
}

/* A jump, with the instruction after it, which the processor does first. A register the jump goes by, but which that
 * instruction changes, is kept aside. Places to go are addresses until all are known. */
static void put_jump(const a_insn *x, const a_insn *slot) {
    const uint32_t after = x->addr + 8;
    const unsigned changed = changes(slot);
    unsigned s = x->rs, t = x->rt;
    int op = -1, not = -1, likely = 0, link = 0;
    switch (x->op) {
    case A_J: put_simple(slot); put(O_J, 1, 0, 0, x->target); return;
    case A_JAL: put_simple(slot); put(O_JAL, 1, 0, 0, x->target); put(O_NOP, 0, 0, 0, after); return;
    case A_JR: case A_JALR:
        if (changed && changed == s) { put(O_MOVE, SCRATCH, s, 0, 0); s = SCRATCH; }
        put_simple(slot);
        if (x->op == A_JR) put(O_JR, s, 0, 0, 0); else put(O_JALR, s, x->rd, 0, after);
        return;
    case A_BEQL: likely = 1; /* fall through */
    case A_BEQ: op = O_BEQ; not = O_BNE; break;
    case A_BNEL: likely = 1; /* fall through */
    case A_BNE: op = O_BNE; not = O_BEQ; break;
    case A_BLEZL: likely = 1; /* fall through */
    case A_BLEZ: op = O_BLEZ; not = O_BGTZ; t = 0; break;
    case A_BGTZL: likely = 1; /* fall through */
    case A_BGTZ: op = O_BGTZ; not = O_BLEZ; t = 0; break;
    case A_BLTZL: case A_BLTZALL: likely = 1; /* fall through */
    case A_BLTZ: case A_BLTZAL: op = O_BLTZ; not = O_BGEZ; t = 0; link = x->op == A_BLTZAL || x->op == A_BLTZALL; break;
    case A_BGEZL: case A_BGEZALL: likely = 1; /* fall through */
    case A_BGEZ: case A_BGEZAL: op = O_BGEZ; not = O_BLTZ; t = 0; link = x->op == A_BGEZAL || x->op == A_BGEZALL; break;
    case A_BC1TL: likely = 1; /* fall through */
    case A_BC1T: op = O_BC1T; not = O_BC1F; break;
    case A_BC1FL: likely = 1; /* fall through */
    case A_BC1F: op = O_BC1F; not = O_BC1T; break;
    case A_BVTL: likely = 1; /* fall through */
    case A_BVT: op = O_BVT; not = O_BVF; break;
    case A_BVFL: likely = 1; /* fall through */
    case A_BVF: op = O_BVF; not = O_BVT; break;
    default: put(O_UNKNOWN, 0, 0, 0, x->addr); return;
    }
    const uint32_t target = x->addr + 4 + (uint32_t)((int32_t)(int16_t)x->raw * 4);
    unsigned c = 0;
    if (op == O_BC1T || op == O_BC1F || op == O_BVT || op == O_BVF) {
        const int vector = op == O_BVT || op == O_BVF, yes = op == O_BC1T || op == O_BVT;
        s = t = 0;
        c = vector ? x->raw >> 18 & 7 : 0;
        if (!likely && (vector ? slot->op >= A_MFV : slot->op == A_C_COND_S || slot->op == A_CTC1)) {
            put(vector ? O_VCC : O_FCC, SCRATCH, 0, c, 0);
            s = SCRATCH;
            op = yes ? O_BNEZ : O_BEQZ;
        }
    } else {
        if (link || (!likely && changed && (changed == s || changed == t))) {
            const unsigned kept = link ? s : changed;
            put(O_MOVE, SCRATCH, kept, 0, 0);
            if (t == kept && kept) t = SCRATCH;
            if (s == kept) s = SCRATCH;
        }
        if (link) put(O_LI, 31, 0, 0, after);
        if ((op == O_BEQ || op == O_BNE) && (!s || !t)) { s |= t; t = 0; op = op == O_BEQ ? O_BEQZ : O_BNEZ; not = not == O_BEQ ? O_BEQZ : O_BNEZ; }
    }
    if (likely) {                       /* the instruction after it is done only if it jumps */
        put(not, s, t, c, after);
        put_simple(slot);
        put(O_J, link, 0, 0, target);
    } else {
        put_simple(slot);
        put(op, s, t, c, target);
    }
}

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int interp_start(const char *path) {
    size_t n = 0;
    uint8_t *d = (uint8_t *)read_file(path, &n);
    if (!d || n < 52) { free(d); return -1; }
    /* The first segment is the program and what it holds; its own part of code ends with the firmware's stubs. */
    const uint8_t *ph = d + rd32(d + 28);
    const uint32_t offset = rd32(ph + 4), base = rd32(ph + 8), bytes = rd32(ph + 16), info = rd32(ph + 12) & 0x7FFFFFFFu;
    if (offset > n || bytes > n - offset || info + 0x34 > n) { free(d); return -1; }
    const uint8_t *image = d + offset;
    uint32_t top = rd32(d + info + 0x2C), end = rd32(d + info + 0x30), most = 0;
    for (uint32_t at = top; at + 20 <= end && at - base + 20 <= bytes && image[at - base + 8]; at += image[at - base + 8] * 4u) {
        const uint8_t *e = image + (at - base);
        const uint32_t stop = rd32(e + 16) + (e[10] | (uint32_t)e[11] << 8) * 8u;
        if (stop > most) most = stop;
    }
    if (most <= base || most - base > bytes) { free(d); return -1; }
    g_base = base;
    g_words = (most - base) / 4;
    uint32_t *plain = malloc(g_words * sizeof *plain), *aside = malloc(g_words * sizeof *aside);
    g_at = malloc(g_words * sizeof *g_at);
    if (!plain || !aside || !g_at) abort();

    for (uint32_t i = 0; i < g_words; i++) {
        a_insn x, slot;
        a_decode(rd32(image + i * 4), base + i * 4, &x);
        plain[i] = g_count;
        if (!is_jump(&x)) {
            put_simple(&x);
            continue;
        }
        a_decode(i + 1 < g_words ? rd32(image + i * 4 + 4) : 0, base + i * 4 + 4, &slot);
        if (is_jump(&slot)) { put(O_UNKNOWN, 0, 0, 0, x.addr); continue; }       /* data */
        put_jump(&x, &slot);
        i++;
        aside[i] = 1;
        plain[i] = ~0u;
    }
    put(O_UNKNOWN, 0, 0, 0, most);
    /* Those done with a jump may be jumped to as well: once more, by themselves. */
    for (uint32_t i = 0; i < g_words; i++) if (plain[i] == ~0u) {
        a_insn x;
        a_decode(rd32(image + i * 4), base + i * 4, &x);
        plain[i] = g_count;
        put_simple(&x);
        put(O_J, 0, 0, 0, base + i * 4 + 4);
    }
    memcpy(g_at, plain, g_words * sizeof *g_at);
    for (uint32_t at = top; at + 20 <= end; at += image[at - base + 8] * 4u) {
        const uint8_t *e = image + (at - base);
        const uint32_t nids = rd32(e + 12), stubs = rd32(e + 16), count = e[10] | (uint32_t)e[11] << 8;
        if (!e[8] || nids - base + count * 4 > bytes) break;
        for (uint32_t k = 0; k < count; k++) {
            const uint32_t w = (stubs - base) / 4 + k * 2;
            g_at[w] = plain[w] = g_count;
            put(O_FIRMWARE, 0, 0, 0, rd32(image + (nids - base) + k * 4));
            put(O_JR, 31, 0, 0, 0);
        }
    }
    const uint32_t own = g_count;
    for (uint32_t h = 0; h < sizeof HOOK / sizeof *HOOK; h++) {
        const uint32_t w = (HOOK[h].at - base) >> 2;
        if (w >= g_words) continue;
        g_at[w] = g_count;
        put(O_HOOKED, 0, 0, 0, h);
        put(O_J, 2, 0, 0, plain[w]);
    }
    /* From addresses to steps. A call goes by the hooks; a loop within a routine does not. */
    for (uint32_t k = 0; k < g_count; k++) {
        step *s = &g_step[k];
        if (k >= own) { if (s->op == O_J) s->a = 0; continue; }
        if (s->op == O_JAL) k++;
        if (s->op != O_J && s->op != O_JAL && !(s->op >= O_BEQ && s->op <= O_BVF)) continue;
        const uint32_t w = (s->u - base) >> 2;
        s->u = w >= g_words ? plain[g_words - 1] : s->op == O_JAL || (s->op == O_J && s->a) ? g_at[w] : plain[w];
        if (s->op == O_JAL) g_routines++;
    }
    free(plain);
    free(aside);
    free(d);
    g_following = 1;
    return 0;
}
