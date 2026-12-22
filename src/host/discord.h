/* What the player is doing, on Discord: through the program Discord runs on this computer. */
#ifndef MEGPOID_DISCORD_H
#define MEGPOID_DISCORD_H

/* Starts a thread that does the talking. Without an application ID it does nothing. */
void discord_start(void);
/* A sentence for the settings menu. */
const char *discord_status(int english);

#endif
