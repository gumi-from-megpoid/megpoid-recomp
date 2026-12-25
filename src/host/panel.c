#include "panel.h"
#include "../port/port.h"

#include <string.h>

CGFloat put(CGContextRef c, const char *s, CGFloat x, CGFloat base, CGFloat size, art_weight weight, uint32_t colour, align how, CGFloat most) {
    CGFloat w;
    CTFontRef font = art_font(weight, size);
    CGPathRef p = cg_outline(s, font, &w);
    cg_font_release(font);
    const CGFloat k = most > 0 && w > most ? most / w : 1;
    CGContextSaveGState(c);
    CGContextTranslateCTM(c, how == AT_LEFT ? x : how == AT_MIDDLE ? x - w * k / 2 : x - w * k, base);
    CGContextScaleCTM(c, k, 1);
    art_fill(c, p, colour);
    CGContextRestoreGState(c);
    CGPathRelease(p);
    return w * k;
}

static CGFloat width_of(const char *s, size_t n, CTFontRef font) {
    CGFloat w;
    CGPathRelease(cg_outline(str_part(s, n), font, &w));
    return w;
}

/* Whether a line may end between two letters: at a space, and between Japanese ones, but for marks that
 * belong to the one before and brackets that belong to the next. */
static int may_break(uint32_t a, uint32_t b) {
    if (a == ' ') return b != ' ';
    if (b == ' ' || (a < 0x2E80 && b < 0x2E80)) return 0;
    static const char *const NOT_FIRST = "、。，．）」』】〉》！？ーぁぃぅぇぉっゃゅょァィゥェォッャュョ…・：；%),.!?:;", *const NOT_LAST = "（「『【〈《(";
    char s[5], t[5];
    str_put(b, s);
    str_put(a, t);
    return !strstr(NOT_FIRST, s) && !strstr(NOT_LAST, t);
}

int put_lines(CGContextRef c, const char *s, CGFloat x, CGFloat base, CGFloat size, uint32_t colour, CGFloat most, int limit) {
    void *pool = pool_in();
    CTFontRef font = art_font(ART_MEDIUM, size);
    int lines = 0;
    for (; *s && limit--; base += size * 1.4) {
        /* As much as fits, up to where it may be broken; a word that is too long, anywhere. */
        const char *p = s, *end = s, *anywhere = s;
        for (uint32_t letter = str_letter(&p); letter; ) {
            const char *here = p;
            const uint32_t next = str_letter(&p);
            const size_t trimmed = (size_t)(here - s) - (letter == ' ');
            if (width_of(s, trimmed, font) > most) break;
            anywhere = here;
            if (!next || may_break(letter, next)) end = here;
            letter = next;
        }
        if (end == s) end = anywhere;
        if (end == s) str_letter(&end);
        put(c, str_trim(str_part(s, (size_t)(end - s))), x, base, size, ART_MEDIUM, colour, AT_LEFT, most);
        s = end;
        lines++;
    }
    cg_font_release(font);
    pool_out(pool);
    return lines;
}

void box(CGContextRef c, CGFloat x, CGFloat y, CGFloat w, CGFloat h, CGFloat r, uint32_t colour) {
    CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), r, r, NULL);
    art_fill(c, p, colour);
    CGPathRelease(p);
}
