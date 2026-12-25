/* Turns a player's own disc image into the game. Nothing of the game comes with the program: every step runs on
 * the player's computer or phone, and what it makes stays there. */
#ifndef MEGPOID_SETUP_H
#define MEGPOID_SETUP_H

#include <stddef.h>
#include <stdint.h>

/* How far a step is, 0 to 1. Gives 0 to go on, 1 to stop. */
typedef int (*setup_step)(double part, void *arg);

/* All of these give NULL if it worked, or else what is wrong, in words for the player: English, then Japanese after a
 * line break. */

/* iso.c: writes the game's files of the image into the folder `to`, those a computer needs. `image` may be anything
 * SDL opens, such as Android's content:// addresses. */
const char *iso_extract(const char *image, const char *to, setup_step step, void *arg);

/* decrypt.c: the program as it is on the disc, EBOOT.BIN, as an ELF; to be freed. */
const char *eboot_decrypt(const uint8_t *in, size_t bytes, uint8_t **out, size_t *out_bytes);

/* prepare.c: moves it to where a PSP loads a game, and gives it back the names the recompiler looks for. The same as
 * tools/prepare_elf.py. */
const char *elf_prepare(const uint8_t *in, size_t bytes, uint8_t **out, size_t *out_bytes);

#endif
