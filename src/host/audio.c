/* One SDL stream for each of the PSP's channels; SDL mixes them. */
#include "audio.h"

#include <SDL3/SDL.h>
#include <stdio.h>

#define SLOTS 16
#define RATE 44100
#define MAX_FRAMES 4096
/* Sound waiting past this is late sound: drop the backlog instead of keeping the delay. */
#define MAX_QUEUED_BYTES (RATE / 5 * 4)

static SDL_AudioDeviceID g_device;
static SDL_AudioStream *g_stream[SLOTS];

void audio_start(void) {
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, RATE };
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    g_device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!g_device) { fprintf(stderr, "audio: %s; continuing without sound\n", SDL_GetError()); return; }
    for (int i = 0; i < SLOTS; i++) {
        g_stream[i] = SDL_CreateAudioStream(&spec, NULL);
        if (g_stream[i]) SDL_BindAudioStream(g_device, g_stream[i]);
    }
}

void audio_submit(int slot, const int16_t *samples, uint32_t frames, int stereo, uint32_t vl, uint32_t vr) {
    if (slot < 0 || slot >= SLOTS || !g_stream[slot]) return;
    if (SDL_GetAudioStreamQueued(g_stream[slot]) > MAX_QUEUED_BYTES) SDL_ClearAudioStream(g_stream[slot]);
    while (frames) {
        int16_t out[MAX_FRAMES * 2];
        const uint32_t n = frames < MAX_FRAMES ? frames : MAX_FRAMES;
        for (uint32_t i = 0; i < n; i++) {
            const int32_t l = stereo ? samples[i * 2] : samples[i];
            const int32_t r = stereo ? samples[i * 2 + 1] : samples[i];
            out[i * 2] = (int16_t)((l * (int32_t)vl) >> 15);
            out[i * 2 + 1] = (int16_t)((r * (int32_t)vr) >> 15);
        }
        SDL_PutAudioStreamData(g_stream[slot], out, (int)(n * 4));
        samples += n * (stereo ? 2 : 1);
        frames -= n;
    }
}
