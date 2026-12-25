/* The program's instructions for the vector unit, one function each, made by console/to_arm.py or to_ee.py. */
#include "rt.h"
#include <psprecomp/vfpu.h>

/* As src/host/generated.h has it: psprecomp's own leaves the operand prefixes unused, and in force for the next one. */
static void fix_vcmov(uint32_t vd, uint32_t vs, uint32_t cc, uint32_t if_false, int size) {
    int lane[4];
    float old[4];
    psp_vfpu_regs(vd, size, lane);
    for (int i = 0; i < size; i++) old[i] = psp_cpu.v[lane[i]];
    psp_vunary(PSP_VU_MOV, vd, vs, size);
    for (int i = 0; i < size; i++) if ((psp_cpu.vfpu_cc >> (cc == 6 ? (uint32_t)i : cc) & 1u) == (if_false & 1u)) psp_cpu.v[lane[i]] = old[i];
}
#define psp_vcmov fix_vcmov
#include "vfpu.inc"
