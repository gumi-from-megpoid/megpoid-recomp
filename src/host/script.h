/* Playing by script, for tests:
 *   MEGPOID_KEYS="5:start 7.5:cross 9:down+cross"   presses for 0.1 s at those seconds;
 *                "20-25:right" holds; "language" is no
 *                                                 button, but does what F2 does
 *   MEGPOID_SHOTS=2                                 saves the screen every 2 s to <data>/shots;
 *                2@30                               only from 30 s on
 *   MEGPOID_TYPE="GUMI|<back>"                      what to enter each time the game asks for a text;
 *                                                 <back> cancels */
#ifndef MEGPOID_SCRIPT_H
#define MEGPOID_SCRIPT_H

#include <stdint.h>

void     script_start(const char *data_dir);
uint32_t script_buttons(double seconds);
/* What was asked for besides the PSP's buttons since the last look; or, if not 0, asks for that. */
#define SCRIPT_LANGUAGE 0x80000000u
uint32_t script_command(uint32_t add);
void     script_shoot(double seconds);
/* What to type next, or NULL. */
#define SCRIPT_BACK "<back>"
const char *script_typed(void);

#endif
