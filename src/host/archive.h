/* The game's archives: NAME.ZIP, an uncompressed PKZIP file, and NAME.IDX, a BIMV tree of what is where. */
#ifndef MEGPOID_ARCHIVE_H
#define MEGPOID_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>

typedef struct archive archive;

/* NULL if there is no such pair in `dir`. */
archive *archive_open(const char *dir, const char *name);
void archive_close(archive *a);
/* Paths are like "UI/PSP/LOGO.GIM", in capitals or not. For the caller to free, or NULL. */
uint8_t *archive_get(archive *a, const char *path, size_t *size);
int  archive_has(archive *a, const char *path);
/* Puts a file in place of the one at `path`, or adds one. The data is copied. 0 if the path is no good. */
int  archive_put(archive *a, const char *path, const void *data, size_t size);
/* `path` is the same file as `other`. 0 if there is no such file. */
int  archive_link(archive *a, const char *path, const char *other);
int  archive_changed(const archive *a);
/* Writes both files to another folder. The archive's own data is shared with the original's where the
 * disk can do that. 0 if it worked. */
int  archive_save(archive *a, const char *dir);

#endif
