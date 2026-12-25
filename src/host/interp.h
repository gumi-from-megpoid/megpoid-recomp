/* The game's program without a compiler: its instructions are put into a form that is quick to follow, once at the
 * start, and then followed. What each does is psprecomp's, as in the C its recompiler makes, and so are the threads,
 * the firmware and the host's hooks. For phones, where iOS lets no app run code made on the device, and for a computer
 * until the recompiled code is there (code.h). */
#ifndef MEGPOID_INTERP_H
#define MEGPOID_INTERP_H

/* In place of psp_recomp_register(), once the prepared program is in memory. 0 if it worked. */
int interp_start(const char *elf);

#endif
