/* The PSP's registers on a console, in place of psprecomp's own cpu.h: its firmware functions are compiled against
 * this unchanged. Every thread has one of these, and rt_ctx is the running one's. The translated program keeps most
 * of them in the processor's registers; those a firmware function can want are here while it runs.
 * The offsets are known to console/to_arm.py, console/to_ee.py and the assembly beside them. */
#ifndef PSPRECOMP_CPU_H
#define PSPRECOMP_CPU_H
#include <stddef.h>
#include <stdint.h>

enum {
    PSP_REG_ZERO = 0, PSP_REG_AT, PSP_REG_V0, PSP_REG_V1, PSP_REG_A0, PSP_REG_A1, PSP_REG_A2, PSP_REG_A3,
    PSP_REG_T0, PSP_REG_T1, PSP_REG_T2, PSP_REG_T3, PSP_REG_T4, PSP_REG_T5, PSP_REG_T6, PSP_REG_T7,
    PSP_REG_S0, PSP_REG_S1, PSP_REG_S2, PSP_REG_S3, PSP_REG_S4, PSP_REG_S5, PSP_REG_S6, PSP_REG_S7,
    PSP_REG_T8, PSP_REG_T9, PSP_REG_K0, PSP_REG_K1, PSP_REG_GP, PSP_REG_SP, PSP_REG_FP, PSP_REG_RA, PSP_NUM_GPR
};

typedef struct {
    uint32_t r[PSP_NUM_GPR];        /* 0 */
    uint32_t hi, lo, fcc;           /* 128, 132, 136 */
    uint32_t vfpu_cc;               /* 140 */
    uint32_t tmp, lr;               /* 144, 148: within one instruction */
    float    f27, f31;              /* 152, 156 */
    uint32_t host_sp;               /* 160: where C goes on when the program calls the firmware */
    float    f[1];                  /* 164: a firmware function's result, if it is a float */
    int32_t  ticks;                 /* 168: counts down to the next look at the clock, see rt_tick */
    uint32_t pc;
    float    v[128] __attribute__((aligned(16)));   /* 176 */
} __attribute__((aligned(16))) psp_cpu_state;

extern psp_cpu_state *rt_ctx;
#define psp_cpu (*rt_ctx)

static inline int  psp_fpu_cond(void) { return psp_cpu.fcc != 0; }
static inline void psp_fpu_set_cond(int c) { psp_cpu.fcc = c != 0; }
static inline void psp_set_reg(uint32_t i, uint32_t v) { if (i) psp_cpu.r[i] = v; }
#endif
