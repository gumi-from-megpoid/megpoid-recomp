/* Sound files of any kind FFmpeg reads, for the songs of mods. */
#ifndef MEGPOID_AUDIO_FILE_H
#define MEGPOID_AUDIO_FILE_H

#include <stdint.h>

/* Seconds, or 0 if the file cannot be read. */
double audio_file_length(const char *path);
/* From `start` seconds on, 44100 Hz, two channels. It is read by a thread of its own, from the first sample to the
 * last. NULL only if there is no memory for it. */
typedef struct audio_sound audio_sound;
audio_sound *audio_file_start(const char *path, double start, double seconds);
/* Whether the samples before this one are there; 1 also if there will be no more. */
int  audio_sound_ready(const audio_sound *s, int64_t upto);
/* Copies those that there are, and leaves the others as they were. */
void audio_sound_copy(const audio_sound *s, int64_t from, int64_t n, int16_t *to);
/* From any thread, at any time. */
void audio_sound_close(audio_sound *s);

#endif
