/* The PSP's memory on a console, in place of psprecomp's own mem.h: it is where the PSP has it, but for the
 * mirrors that go around the cache, and the video memory, which comes right behind the other: a 3DS cannot have
 * anything at 0x04000000. The game asks where it is (sceGeEdramGetAddr), and keeps a heap of its own there. */
#ifndef PSPRECOMP_MEM_H
#define PSPRECOMP_MEM_H
#include <stdint.h>
#include <string.h>

#ifdef _EE                          /* a PS2 has all its memory from 0 to 0x02000000: see console/to_ee.py */
#define RT_SHIFT      0x08200000u
#define PSP_RAM_BASE  0u
#else
#define RT_SHIFT      0u
#define PSP_RAM_BASE  0x08000000u
#endif
#define PSP_ADDR_MASK 0x3FFFFFFFu
#define PSP_VRAM_BASE (0x0A000000u - RT_SHIFT)
#define PSP_VRAM_SIZE 0x00200000u
#define PSP_RAM_SIZE  0x02000000u

static inline void *rt_ptr(uint32_t a) {
    return (void *)(uintptr_t)(a & PSP_ADDR_MASK);
}
static inline void *psp_mem_ptr(uint32_t a, uint32_t size) {
    const uint32_t at = a & PSP_ADDR_MASK;
    return at >= 0x08800000u - RT_SHIFT && at < PSP_VRAM_BASE + PSP_VRAM_SIZE && size <= PSP_VRAM_BASE + PSP_VRAM_SIZE - at ? (void *)(uintptr_t)at : NULL;
}
#define RT_ACCESS(name, type) \
    static inline type psp_read##name(uint32_t a) { type v; memcpy(&v, rt_ptr(a), sizeof v); return v; } \
    static inline void psp_write##name(uint32_t a, type v) { memcpy(rt_ptr(a), &v, sizeof v); }
RT_ACCESS(8, uint8_t)
RT_ACCESS(16, uint16_t)
RT_ACCESS(32, uint32_t)
RT_ACCESS(_f32, float)
static inline int psp_mem_write_block(uint32_t a, const void *s, uint32_t n) { memcpy(rt_ptr(a), s, n); return 0; }
static inline int psp_mem_read_block(void *d, uint32_t a, uint32_t n) { memcpy(d, rt_ptr(a), n); return 0; }
#endif
