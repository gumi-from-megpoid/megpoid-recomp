/* The song list, one step at a time. */
#ifndef MEGPOID_SCROLL_H
#define MEGPOID_SCROLL_H

#include <stdint.h>

/* Once, before the game starts: from then on it gets its buttons by way of here. */
void scroll_open(void);
/* From list.c, before a page moves on: (page, the seconds that pass for it). Gives the seconds to use. */
float scroll_on_page(uint32_t page, float seconds);
/* This page has rows that change. */
void scroll_on_rows(uint32_t page);
/* Whether rows are on their way, from any thread: a new one is still outside the picture then. */
int scroll_moving(void);

#endif
