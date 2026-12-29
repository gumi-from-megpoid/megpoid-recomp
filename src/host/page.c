#include "page.h"
#include "welcome.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* An element is a list: its kind, its attributes, a text and a list of what is in it. */
enum { KIND, WITH, TEXT, INSIDE };

static const char *kind(const bimv *e) { return e && e->type == BIMV_LIST && e->count && e->item[KIND]->type == BIMV_STRING ? e->item[KIND]->s : ""; }
static bimv *with(const bimv *e) { return e->count > WITH && e->item[WITH]->type == BIMV_DICT ? e->item[WITH] : NULL; }
static const char *has(const bimv *e, const char *key) { return *kind(e) && with(e) ? bimv_text(with(e), key) : ""; }
static bimv *inside(const bimv *e) { return e->type == BIMV_LIST && e->count > INSIDE && e->item[INSIDE]->type == BIMV_LIST ? e->item[INSIDE] : NULL; }

static void set_number(bimv *e, const char *key, float v) {
    char s[32];
    snprintf(s, sizeof s, "%g", (double)roundf(v));   /* whole: many are there already, and take no room */
    if (with(e)) bimv_set(with(e), key, bimv_string(s));
}

static void take(bimv *list, int i) {
    bimv_free(list->item[i]);
    memmove(list->item + i, list->item + i + 1, (size_t)(--list->count - i) * sizeof *list->item);
}

/* ---- parts by name -------------------------------------------------------- */

static bimv *find(bimv *e, const char *name) {
    if (!strcmp(has(e, "Name"), name)) return e;
    bimv *in = inside(e);
    for (int i = 0; in && i < in->count; i++) { bimv *f = find(in->item[i], name); if (f) return f; }
    return NULL;
}

/* Everything called `name`, and the animations of it. */
static int remove_named(bimv *e, const char *name) {
    bimv *in = inside(e);
    int n = 0;
    for (int i = 0; in && i < in->count; i++) {
        if (!strcmp(has(in->item[i], "Name"), name) || !strcmp(has(in->item[i], "Storyboard.TargetName"), name)) { take(in, i--); n++; }
        else n += remove_named(in->item[i], name);
    }
    return n;
}

static void each(bimv *e, void (*what)(bimv *)) {
    what(e);
    bimv *in = inside(e);
    for (int i = 0; in && i < in->count; i++) each(in->item[i], what);
}

static void hide(bimv *e) { if (with(e)) bimv_set(with(e), "Visibility", bimv_string("Collapsed")); }
static void drop(bimv *e, const char *key) {
    bimv *w = with(e);
    for (int i = 0; w && i + 1 < w->count; i += 2)
        if (w->item[i]->type == BIMV_STRING && !strcmp(w->item[i]->s, key)) { take(w, i); take(w, i); return; }
}

/* ---- pages with something to take out ------------------------------------- */

static int start_menu(bimv *root) {
    bimv *load = find(root, "canvas1"), *new = find(root, "canvas");
    if (!load || !new || !remove_named(root, "canvas2")) return 0;
    remove_named(root, "image5");
    remove_named(root, "image12");
    bimv_set(with(load), "Margin", bimv_string("0,0,-85,40"));
    bimv_set(with(new), "Margin", bimv_string("0,0,-84,11"));
    return 1;
}

int page_hide_start(bimv *root) {
    static const char *const BUTTON[] = { "canvas1", "canvas" };
    if (strcmp(has(root, "Class"), "StartMenu.MainPage")) return 0;
    for (int i = 0; i < 2; i++) {
        bimv *b = find(root, BUTTON[i]);
        if (!b) return 0;
        drop(b, "KeyDown");
        /* Its pictures, and what animates them. */
        for (bimv *in = inside(b); in && in->count; ) {
            char name[64];
            snprintf(name, sizeof name, "%s", has(in->item[0], "Name"));
            take(in, 0);
            if (*name) remove_named(root, name);
        }
    }
    return 1;
}

/* The third of three buttons, and the others to the middle. */
#define SAVE_SHIFT 54
static void save_button(bimv *e) {
    bimv *in = inside(e);
    for (int i = 0; in && i < in->count; i++) {
        bimv *b = in->item[i];
        const float x = strtof(has(b, "Canvas.Left"), NULL), y = strtof(has(b, "Canvas.Top"), NULL);
        if (y < 118 || y > 128 || !*has(b, "Canvas.Left") || !strncmp(has(b, "Source"), "oraobi", 6)) continue;
        if (!strcmp(kind(b), "Image") && x >= 299) take(in, i--);
        else set_number(b, "Canvas.Left", x + SAVE_SHIFT);
    }
}
static int save_menu(bimv *root) {
    static const char *const GONE[] = { "_3", "image4_Copy", "image5_Copy", "image6_Copy", "image10", "image11" };
    if (!find(root, "_3")) return 0;
    for (size_t i = 0; i < sizeof GONE / sizeof *GONE; i++) remove_named(root, GONE[i]);
    each(root, save_button);
    return 1;
}

/* The last of four rows, and the plate behind them ends higher. The game looks for these parts by name when
 * the page opens, so they stay, unseen and out of the cursor's way. */
#define OPTION_ROW 23
static void option_plate(bimv *e) {
    /* The page's title, further from the hints. */
    if (!strcmp(has(e, "Source"), "option")) set_number(e, "Canvas.Left", 172);
    const float y = strtof(has(e, "Canvas.Top"), NULL);
    if (!strncmp(has(e, "Source"), "ora_", 4)) {
        if (y == 77) set_number(e, "Height", 139 - OPTION_ROW);
        if (y == 216) set_number(e, "Canvas.Top", y - OPTION_ROW);
    }
    if (y == 194 && !strcmp(has(e, "Source"), "yer_line")) hide(e);
}
static int option_menu(bimv *root) {
    static const char *const GONE[] = { "image9", "image10", "image11", "image6_Copy", "image7_Copy", "image8_Copy" };
    bimv *row = find(root, "datains"), *text = find(root, "datains_cap");
    if (!row || !text) return 0;
    for (size_t i = 0; i < sizeof GONE / sizeof *GONE; i++) remove_named(root, GONE[i]);
    hide(row);
    hide(text);
    drop(row, "KeyDown");
    drop(row, "GotFocus");
    each(root, option_plate);
    return 1;
}

/* Each text is alone in its button, so its depth says nothing; without it there is room for two more buttons.
 * IsHitTestVisible has to stay: a text without it turns red once it was chosen. */
static void no_depth(bimv *e) { if (!strcmp(kind(e), "TextBlock")) drop(e, "Canvas.ZIndex"); }

/* The main menu: the old Options button becomes Settings in place (keeping the other indices and the starting
 * cursor), a button for the online ranking goes after the last one, and the co-op is one way of two to play online.
 * What an item does by itself is in a list of its own; the replaced and new ones have none: see home.c. */
static int game_menu(bimv *root) {
    bimv *box = find(root, "listbox"), *opt = find(root, "_1"), *opt_text = find(root, "__1");
    bimv *last = find(root, "_8"), *online = find(root, "__3");
    if (!box || !inside(box) || !opt || !opt_text || !last || !online || find(root, "_9")) return 0;
    for (bimv *in = inside(opt); in; ) {
        int i = 0;
        while (i < in->count && !strcmp(kind(in->item[i]), "TextBlock")) i++;
        if (i == in->count) break;
        take(in, i);
    }
    bimv_set(with(opt_text), "Text", bimv_string("\x83\x56\x83\x58\x83\x65\x83\x80\x90\xDD\x92\xE8"));                  /* Settings */
    bimv *item = bimv_copy(last), *in = inside(item);
    for (int i = 0; in && i < in->count; i++) if (strcmp(kind(in->item[i]), "TextBlock")) take(in, i--);
    bimv *text = find(item, "__8");
    if (!text) { bimv_free(item); return 0; }
    bimv_set(with(item), "Name", bimv_string("_9"));
    bimv_set(with(text), "Name", bimv_string("__9"));
    bimv_set(with(text), "Text", bimv_string("\x83\x89\x83\x93\x83\x4C\x83\x93\x83\x4F"));                            /* Ranking */
    bimv_add(inside(box), item);
    each(box, no_depth);
    bimv_set(with(online), "Text", bimv_string("\x83\x49\x83\x93\x83\x89\x83\x43\x83\x93\x83\x76\x83\x8C\x83\x43"));  /* Online Play */
    return 1;
}

/* The players in a room: lines for four, where there were two. */
static int players(bimv *root) {
    bimv *grid = find(root, "LayoutRoot"), *first = find(root, "_1"), *second = find(root, "_2");
    bimv *in = grid ? inside(grid) : NULL;
    if (!in || !first || !second || strcmp(kind(first), "TextBlock") || find(root, "_3")) return 0;
    const int buttons = find(root, "_2_Copy") != NULL;           /* below, where the host is */
    const float from = buttons ? 105 : 107, apart = buttons ? 12 : 19;
    int at = 0;
    while (at < in->count && in->item[at] != second) at++;
    if (at == in->count) return 0;
    for (int i = 0; i < 4; i++) {
        char name[8], place[32];
        snprintf(name, sizeof name, "_%d", i + 1);
        snprintf(place, sizeof place, "17,%g,59,0", (double)(from + apart * (float)i));
        if (!i) { bimv_set(with(first), "Margin", bimv_string(place)); continue; }
        bimv *line = bimv_copy(first);
        bimv_set(with(line), "Name", bimv_string(name));
        bimv_set(with(line), "Margin", bimv_string(place));
        if (i == 1) { bimv_free(second); in->item[at] = line; }
        else bimv_add(in, line);
    }
    return 1;
}

/* ---- the hints in the top bar ---------------------------------------------- */

#define SCREEN 480
#define HINTS  8
#define TEXT_AT 2.0f       /* from a picture to its text */
#define GAP    5.0f        /* and from there to the next */
#define LEAST  262.0f      /* titles of screens end here */

/* Where in its picture a button is, in parts of its width. */
static const struct { const char *source; float from, to; } SIGN[] = {
    { "PS_b_updown", 0.19f, 0.81f }, { "PS_b_leftright", 0, 0.72f }, { "PS_b_cross", 0, 0.56f },
    { "PS_b_L", 0.03f, 0.97f }, { "PS_b_R", 0.03f, 0.97f }, { "PS_b_start", 0, 1 }, { "PS_b_", 0.22f, 0.78f },
};
/* Shift-JIS, and how wide the English is in the size of these hints. */
static const struct { const char *text; float wide; } WORD[] = {
    { "\x8C\x88\x92\xE8", 17 },                              /* OK */
    { "\x96\xDF\x82\xE9", 28 },                              /* Back */
    { "\x91\x49\x91\xF0", 35 },                              /* Select */
    { "\x95\xCF\x8D\x58", 44 },                              /* Change */
    { "\x95\xD2\x8F\x57", 24 },                              /* Edit */
    { "\x8D\xED\x8F\x9C", 37 },                              /* Delete */
    { "\x8E\x8E\x92\xAE", 45 },                              /* Preview */
    { "\x83\x81\x83\x6A\x83\x85\x81\x5B", 32 },              /* Menu */
    { "\x83\x8A\x83\x58\x83\x67", 22 },                      /* List */
    { "\x8B\xC8\x91\x49\x91\xF0", 33 },                      /* Songs */
    { "\x83\x8A\x83\x58\x83\x67\x96\xBC\x95\xCF\x8D\x58", 48 }, /* Rename */
};

/* The language can change while the page is open, so there is room for either. The game breaks a line of
 * Japanese by the size of its font, which is larger than it is drawn; what is over may lie under the next. */
#define KANJI_SEEN 11
#define KANJI_ROOM 16
static int kanji(int word) { return (int)strlen(WORD[word].text) / 2; }
static float room_for(int word, float squeeze) { return fmaxf((float)(kanji(word) * KANJI_SEEN), WORD[word].wide * squeeze); }

/* Its place, whether it is set from the left or by a margin from the right. */
static int margin(const bimv *e, float m[4]) { return sscanf(has(e, "Margin"), "%f,%f,%f,%f", &m[0], &m[1], &m[2], &m[3]) == 4; }
static int place(const bimv *e, float *x, float *y, float *w) {
    float m[4];
    *w = strtof(has(e, "Width"), NULL);
    if (*w <= 0) return 0;
    if (*has(e, "Canvas.Left")) { *x = strtof(has(e, "Canvas.Left"), NULL); *y = strtof(has(e, "Canvas.Top"), NULL); return 1; }
    if (!margin(e, m) || strcmp(has(e, "HorizontalAlignment"), "Right")) return 0;
    *x = SCREEN - m[2] - *w;
    *y = m[1];
    return 1;
}
static void move(bimv *e, float x, float w) {
    float m[4];
    if (*has(e, "Canvas.Left")) set_number(e, "Canvas.Left", x);
    else if (margin(e, m)) {
        char s[96];
        snprintf(s, sizeof s, "%g,%g,%g,%g", (double)m[0], (double)m[1], (double)roundf(SCREEN - x - w), (double)m[3]);
        bimv_set(with(e), "Margin", bimv_string(s));
    }
    set_number(e, "Width", w);
}

typedef struct { bimv *e; float x, w; int word, sign; } hint;
static int by_x(const void *a, const void *b) { const hint *p = a, *q = b; return p->x < q->x ? -1 : p->x > q->x; }

/* The bar among the parts of one element: pictures of buttons, each with its text after it. */
static int hints(bimv *e) {
    bimv *in = inside(e), *cap = NULL, *bar = NULL;
    hint h[2 * HINTS];
    int n = 0;
    for (int i = 0; in && i < in->count; i++) {
        bimv *b = in->item[i];
        const char *source = has(b, "Source");
        float x, y, w;
        if (!place(b, &x, &y, &w) || y > 16 || x < 180) continue;
        if (!strcmp(kind(b), "Image")) {
            if (!strcmp(source, "o_line2")) { if (cap) return 0; cap = b; continue; }
            if (!strcmp(source, "o_line1")) { if (bar) return 0; bar = b; continue; }
            for (size_t k = 0; k < sizeof SIGN / sizeof *SIGN; k++)
                if (!strncmp(source, SIGN[k].source, strlen(SIGN[k].source))) {
                    if (n == 2 * HINTS) return 0;
                    h[n++] = (hint){ b, x + w * SIGN[k].from, w, -1, (int)k };
                    break;
                }
        } else if (!strcmp(kind(b), "TextBlock")) {
            for (size_t k = 0; k < sizeof WORD / sizeof *WORD; k++)
                if (!strcmp(has(b, "Text"), WORD[k].text)) {
                    if (n == 2 * HINTS) return 0;
                    h[n++] = (hint){ b, x, w, (int)k, -1 };
                }
        }
    }
    if (n < 2 || n % 2 || !cap || !bar) return 0;
    qsort(h, (size_t)n, sizeof *h, by_x);
    float all = 0, words = 0, cap_x, bar_x, y, cap_w, bar_w;
    for (int i = 0; i < n; i += 2) {
        if (h[i].sign < 0 || h[i + 1].word < 0) return 0;
        all += h[i].w * (SIGN[h[i].sign].to - SIGN[h[i].sign].from) + TEXT_AT + GAP;
        words += room_for(h[i + 1].word, 1);
    }
    place(cap, &cap_x, &y, &cap_w);
    place(bar, &bar_x, &y, &bar_w);
    if (bar_x + bar_w < SCREEN - 2) return 0;
    /* As wide as it has to be, but not over a title: then the words are set closer. */
    const float least = cap_x + 8 < LEAST ? cap_x + 8 : LEAST, most = SCREEN - least - all;
    const float squeeze = words > most ? most / words : 1;
    words = 0;
    for (int i = 0; i < n; i += 2) words += room_for(h[i + 1].word, squeeze);
    float x = SCREEN - all - words;
    move(cap, x - 8 - cap_w / 2, cap_w);
    move(bar, x - 8 + cap_w / 2, SCREEN - (x - 8 + cap_w / 2));
    for (int i = 0; i < n; i += 2) {
        const float from = SIGN[h[i].sign].from, to = SIGN[h[i].sign].to, wide = room_for(h[i + 1].word, squeeze);
        move(h[i].e, x - h[i].w * from, h[i].w);
        x += h[i].w * (to - from) + TEXT_AT;
        move(h[i + 1].e, x, fmaxf(ceilf(wide), (float)(kanji(h[i + 1].word) * KANJI_ROOM)) + 1);
        x += wide + GAP;
    }
    return 1;
}

static int all_hints(bimv *e) {
    int n = hints(e);
    bimv *in = inside(e);
    for (int i = 0; in && i < in->count; i++) n += all_hints(in->item[i]);
    return n;
}

/* The game does not know these; without them a page is never longer than it was. */
static void shorten(bimv *e) {
    static const char *const IDLE[] = { "LayoutOverrides", "Ignorable", "Stretch", "TextWrapping", "RenderTransformOrigin" };
    for (size_t k = 0; *kind(e) && k < sizeof IDLE / sizeof *IDLE; k++) drop(e, IDLE[k]);
}

int page_edit(bimv *root) {
    if (strcmp(kind(root), "UserControl")) return 0;
    static const struct { const char *page; int (*edit)(bimv *); } EDITS[] = {
        { "StartMenu.MainPage", start_menu }, { "_800_Save.MainPage", save_menu }, { "_700_Option.MainPage", option_menu },
        { "_543_Entry.MainPage", players }, { "GameMenu.MainPage", game_menu },
    };
    int n = 0;
    for (size_t i = 0; i < sizeof EDITS / sizeof *EDITS; i++) if (!strcmp(has(root, "Class"), EDITS[i].page)) n += EDITS[i].edit(root);
    n += all_hints(root);
    if (n) each(root, shorten);
    return n;
}
