/* Files read ahead: see ahead.c. psprecomp's file functions are compiled with this before them. */
#ifndef MEGPOID_AHEAD_H
#define MEGPOID_AHEAD_H
#include <stdio.h>
FILE *ahead_open(const char *name, const char *mode);
int ahead_close(FILE *f);
size_t ahead_read(void *to, size_t one, size_t count, FILE *f);
int ahead_seek(FILE *f, long by, int from);
long ahead_tell(FILE *f);
void ahead_start(void);
void ahead_stop(void);
#ifdef AHEAD
#define fopen ahead_open
#define fclose ahead_close
#define fread ahead_read
#define fseek ahead_seek
#define ftell ahead_tell
#endif
#endif
