/* Included into the game's generated code by tools/fix_generated.py. */
#ifndef MEGPOID_GENERATED_H
#define MEGPOID_GENERATED_H

#include "caption.h"
#include "home.h"
#include "mods.h"
#include "list.h"
#include "notes.h"
#include "osk.h"
#include "page.h"
#include "save.h"
#include "session.h"
#include "stage.h"
#include "unlock.h"
#include "preempt.h"
#include "state.h"
#include "text.h"

#include <psprecomp/cpu.h>
#include <psprecomp/vfpu.h>
#include <math.h>

/* PSP_LOOP stands at every backward jump. */
#define PSP_LOOP(a) do { if (__builtin_expect(preempt_due, 0)) preempt(); } while (0)
#define SAS_SET_VOICE 0x99944089u
#define psp_hle_call(nid) (preempt_calls++, (nid) == SAS_SET_VOICE ? caption_on_voice() : 0, psp_hle_call(nid))

/* A float that is whole already, as the bits of an integer: out of range gives the nearest. */
static inline float fix_to_word(float v) {
    return psp_bits_to_f32(v != v || v >= 2147483648.0f ? 0x7FFFFFFFu
                         : v <= -2147483648.0f ? 0x80000000u : (uint32_t)(int32_t)v);
}

/* psprecomp's vcmov leaves the operand prefixes unused, and in force for the next instruction. A
 * vmov takes them; the lanes whose condition fails are then put back. */
static inline void fix_vcmov(uint32_t vd, uint32_t vs, uint32_t cc, uint32_t if_false, int size) {
    int lane[4];
    float old[4];
    psp_vfpu_regs(vd, size, lane);
    for (int i = 0; i < size; i++) old[i] = psp_cpu.v[lane[i]];
    psp_vunary(PSP_VU_MOV, vd, vs, size);
    for (int i = 0; i < size; i++) {
        const uint32_t bit = cc == 6 ? (uint32_t)i : cc;
        if ((psp_cpu.vfpu_cc >> bit & 1u) == (if_false & 1u)) psp_cpu.v[lane[i]] = old[i];
    }
}
#define psp_vcmov fix_vcmov

#endif
