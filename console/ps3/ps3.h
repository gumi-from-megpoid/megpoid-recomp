#ifndef MEGPOID_PS3_H
#define MEGPOID_PS3_H

#include <stdint.h>

extern int ps3_aspect; /* 0 = 16:9 / PSP fit, 1 = 4:3 */

int  ps3_gfx_init(int aspect_4_3);
void ps3_gfx_set_aspect(int aspect_4_3);
void ps3_gfx_shutdown(void);

int  ps3_audio_init(void);
void ps3_audio_submit(int slot, const int16_t *pcm, uint32_t frames, int stereo, uint32_t vl, uint32_t vr);
void ps3_audio_shutdown(void);

int  ps3_net_init(void);
void ps3_net_shutdown(void);

void ps3_poll_input(void);

/* Big-endian crossplay conversion helpers for 32-bit wire fields. */
static inline uint32_t ps3_le32(uint32_t v) {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(v);
#else
    return v;
#endif
}

static inline uint16_t ps3_le16(uint16_t v) {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap16(v);
#else
    return v;
#endif
}

#endif
