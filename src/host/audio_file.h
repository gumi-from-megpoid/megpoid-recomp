/* Sound files of any kind FFmpeg reads, for the songs of mods. */
#ifndef MEGPOID_AUDIO_FILE_H
#define MEGPOID_AUDIO_FILE_H

#include <stdint.h>

/* Seconds, or 0 if the file cannot be read. */
double audio_file_length(const char *path);
/* From `start` seconds on, 44100 Hz, two channels, for the caller to free. NULL if it cannot be read. */
int16_t *audio_file_read(const char *path, double start, double seconds, int64_t *samples);

#endif
