#include "match.h"

#include <string.h>

uint32_t match_key(int number, const char *title) {
    if (number > 0 && number <= 100) return (uint32_t)number;
    uint32_t h = 0x811C9DC5u;
    for (; *title; title++) h = (h ^ (uint8_t)*title) * 0x01000193u;
    return h | 0x80000000u;
}

/* The nth bit that is set, by a random number. */
static int one_of(unsigned bits, uint32_t random) {
    int n = (int)(random % (unsigned)__builtin_popcount(bits));
    for (int i = 0; i < 32; i++) if (bits >> i & 1 && !n--) return i;
    return 0;
}

int match_choose(const match_vote vote[MATCH_PLAYERS], unsigned there, uint32_t random, match_vote *out) {
    unsigned top = 0;                       /* the first voter of each song that leads */
    int most = 0;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        if (!(there >> i & 1) || !vote[i].song) continue;
        int n = 0, first = 1;
        for (int k = 0; k < MATCH_PLAYERS; k++) {
            if (!(there >> k & 1) || vote[k].song != vote[i].song) continue;
            n++;
            if (k < i) first = 0;
        }
        if (!first || n < most) continue;
        top = n > most ? 1u << i : top | 1u << i;
        most = n;
    }
    if (!top) return 0;
    out->song = vote[one_of(top, random)].song;
    int wants[5] = { 0 }, best = 0;
    for (int i = 0; i < MATCH_PLAYERS; i++)
        if (there >> i & 1 && vote[i].song == out->song && vote[i].level >= 1 && vote[i].level <= 4 && ++wants[vote[i].level] > best) best = wants[vote[i].level];
    unsigned levels = 0;
    for (int l = 1; l <= 4; l++) if (best && wants[l] == best) levels |= 1u << l;
    out->level = levels ? one_of(levels, random >> 8) : 1;
    return 1;
}

unsigned match_winners(const uint32_t score[MATCH_PLAYERS], unsigned played) {
    unsigned who = 0;
    uint32_t top = 1;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        if (!(played >> i & 1) || score[i] < top) continue;
        who = score[i] > top || !who ? 1u << i : who | 1u << i;
        top = score[i];
    }
    return who;
}

int match_rank(const uint32_t score[MATCH_PLAYERS], unsigned there, int player) {
    int n = 1;
    for (int i = 0; i < MATCH_PLAYERS; i++) n += there >> i & 1 && score[i] > score[player];
    return n;
}

static match_song *song_of(match_table *t, uint32_t key) {
    for (int i = 0; i < t->songs; i++) if (t->song[i].song == key) return &t->song[i];
    if (t->songs == MATCH_SONGS) return NULL;
    match_song *s = &t->song[t->songs++];
    memset(s, 0, sizeof *s);
    s->song = key;
    return s;
}

void match_add(match_table *t, match_vote played, const uint32_t score[MATCH_PLAYERS], unsigned who) {
    const unsigned won = match_winners(score, who);
    match_song *s = song_of(t, played.song);
    t->rounds++;
    for (int i = 0; i < MATCH_PLAYERS; i++) {
        if (!(who >> i & 1)) continue;
        t->total[i] += score[i];
        t->wins[i] = (uint16_t)(t->wins[i] + (won >> i & 1));
        if (s && (score[i] > s->best[i] || !s->level[i])) { s->best[i] = score[i]; s->level[i] = (uint8_t)played.level; }
    }
}

void match_forget(match_table *t, int player) {
    t->total[player] = 0;
    t->wins[player] = 0;
    for (int i = 0; i < t->songs; i++) t->song[i].best[player] = t->song[i].level[player] = 0;
}

void match_put(match_table *t, const match_song *s) { match_song *to = s->song ? song_of(t, s->song) : NULL; if (to) *to = *s; }

void match_pack(const uint8_t *notes, int from, uint8_t out[MATCH_NOTES / 2], int count) {
    memset(out, 0, MATCH_NOTES / 2);
    for (int i = 0; i < MATCH_NOTES && from + i < count; i++) out[i / 2] |= (uint8_t)((notes[from + i] & 15) << (i & 1 ? 4 : 0));
}

int match_note(const uint8_t packed[MATCH_NOTES / 2], int from, int note) {
    if (note < from) return 1;
    note -= from;
    return note < MATCH_NOTES ? packed[note / 2] >> (note & 1 ? 4 : 0) & 15 : 0;
}
