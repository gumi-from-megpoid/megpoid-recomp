/* A point times a matrix, vtfm, against the product of the two matrices, vmmul: the point is a column of the second. */
#include <psprecomp/cpu.h>
#include <psprecomp/vfpu.h>

#include <math.h>
#include <stdio.h>

/* What vfpu.c needs of the rest. */
psp_cpu_state psp_cpu;
float psp_read_f32(uint32_t addr) { (void)addr; return 0; }
void psp_write_f32(uint32_t addr, float v) { (void)addr; (void)v; }

int main(void) {
    static const uint32_t OF[2] = { 0, 0x20 };          /* M000 and E000 */
    int bad = 0;
    for (int size = 2; size <= 4; size++)
        for (int turned = 0; turned < 2; turned++) {
            for (int i = 0; i < 128; i++) psp_cpu.v[i] = (float)((i * 37 + 11) % 23) - 9;
            psp_vmmul(8, OF[turned], 4, size);           /* M200 = M000 M100 */
            psp_vtfm(12, OF[turned], 4, size);           /* C300 = M000 C100 */
            int whole[4], one[4];
            psp_vfpu_regs(8, size, whole);
            psp_vfpu_regs(12, size, one);
            for (int i = 0; i < size; i++) bad += fabsf(psp_cpu.v[whole[i]] - psp_cpu.v[one[i]]) > 1e-3f;
        }
    printf("vtfm: %s\n", bad ? "FAILED" : "passed");
    return bad != 0;
}
