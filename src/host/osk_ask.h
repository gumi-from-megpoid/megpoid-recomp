/* Between the part of osk.h that the game talks to and the prompt the player does: osk_mac.m, or
 * osk_panel.c everywhere else. Main thread. */
#ifndef MEGPOID_OSK_ASK_H
#define MEGPOID_OSK_ASK_H

#include <stdint.h>

#define OSK_MOST 255            /* psprecomp's: a text's limit is no more */

typedef struct {
    int limit, needed;          /* letters; whether an empty text is no answer */
    char name[96], hint[200];   /* what stands above it; under that, or "" for how long it can be */
    uint16_t text[OSK_MOST + 1];/* what it starts with, then what was entered */
} osk_question;

void osk_question_now(osk_question *q);
/* NULL if the player backed out. */
void osk_answer(const uint16_t *text);
int  osk_blank(const uint16_t *text);
int  osk_from_utf8(const char *s, int limit, uint16_t *out);

#endif
