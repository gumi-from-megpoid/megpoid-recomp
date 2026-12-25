/* The game's own code, for a program that came without it: a library that the player's computer made of their disc
 * (kit/make.py), or else the interpreter. */
#ifndef MEGPOID_CODE_H
#define MEGPOID_CODE_H

/* Finds it beside the prepared program, once that is in memory. 0 if the game can run. */
int code_start(const char *elf);
/* Whether `elf` has a library that this program can use. */
int code_there(const char *elf);

/* What such a library is called, and what it holds beside psp_recomp_register(): MEGPOID_KIT, which names the headers
 * it was made with. One made for another version of this program is left alone. */
#if defined(_WIN32)
#define CODE_FILE "code.dll"
#elif defined(__APPLE__)
#define CODE_FILE "code.dylib"
#else
#define CODE_FILE "code.so"
#endif

#endif
