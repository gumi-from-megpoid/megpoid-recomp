#ifndef MEGPOID_AUDIO_H
#define MEGPOID_AUDIO_H

#include <stdint.h>

/* After window_open(). Without a sound device the game runs silent. */
void audio_start(void);
/* Fits psp_audio_set_sink; runs on guest threads. Volumes are 0x8000 at full. */
void audio_submit(int slot, const int16_t *samples, uint32_t frames, int stereo, uint32_t vl, uint32_t vr);

#endif
