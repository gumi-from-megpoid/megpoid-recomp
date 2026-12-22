/* A texture's row takes at least 16 bytes. The game's smaller pictures (16 pixels of 4 bits) say
 * less, and psprecomp then finds no blocks in a row of them and shows their first eight rows over
 * and over. */
#ifndef MEGPOID_TEX_ROW_H
#define MEGPOID_TEX_ROW_H

#include <psprecomp/render.h>

static inline psp_draw_state tex_row_fixed(const psp_draw_state *st) {
    static const int BITS[8] = { 16, 16, 16, 32, 4, 8, 16, 32 };
    psp_draw_state s = *st;
    if (s.tex_enable && s.tex_fmt >= 0 && s.tex_fmt < 8 && s.tex_bw * BITS[s.tex_fmt] < 128) s.tex_bw = 128 / BITS[s.tex_fmt];
    return s;
}

#endif
