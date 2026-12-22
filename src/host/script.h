/* Playing by script, for tests:
 *   MEGPOID_KEYS="5:start 7.5:cross 9:down+cross"   presses for 0.1 s at those seconds;
 *                "20-25:right" holds; "language" and "menu" are
 *                                                 no buttons, but do what F2 and Esc do
 *   MEGPOID_SHOTS=2                                 saves the screen every 2 s to <data>/shots */
#ifndef MEGPOID_SCRIPT_H
#define MEGPOID_SCRIPT_H

#include <stdint.h>

void     script_start(const char *data_dir);
uint32_t script_buttons(double seconds);
/* What was asked for besides the PSP's buttons since the last look; or, if not 0, asks for that. */
#define SCRIPT_LANGUAGE 0x80000000u
#define SCRIPT_MENU     0x40000000u
uint32_t script_command(uint32_t add);
void     script_shoot(double seconds);

#endif
