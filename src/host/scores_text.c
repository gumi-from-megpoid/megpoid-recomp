/* The lines that go to the server and come from it: see server/src/worker.js. */
#include "scores.h"
#include "../port/port.h"

#include <stdlib.h>
#include <string.h>

int score_write(const score *s, char *out, int size) {
    const int n = snprintf(out, (size_t)size, "score\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\n", s->song, s->level, s->score, s->combo,
                           s->count[0], s->count[1], s->count[2], s->count[3], s->count[4], s->grade, s->title);
    return n < size ? n : 0;
}

/* The next field of a line, "" past the last one. */
static const char *field(const char **s) { const char *f = str_cut(s, "\t"); return f ? f : ""; }

int score_read(const char *line, score *out) {
    void *pool = pool_in();
    memset(out, 0, sizeof *out);
    const int is = !strcmp(field(&line), "score");
    out->song = (uint32_t)strtoul(field(&line), NULL, 10);
    out->level = atoi(field(&line));
    out->score = atoi(field(&line));
    out->combo = atoi(field(&line));
    for (int i = 0; i < 5; i++) out->count[i] = atoi(field(&line));
    out->grade = atoi(field(&line));
    snprintf(out->title, sizeof out->title, "%s", field(&line));
    pool_out(pool);
    return is && out->song && out->level >= 1 && out->level <= 4 && out->score > 0;
}

int top_read(const char *text, top_list *out) {
    void *pool = pool_in();
    const char *line = str_cut(&text, "\n");
    const int ok = line && !strcmp(line, "ok");
    out->players = out->rank = out->score = out->rows = 0;
    while (ok && (line = str_cut(&text, "\n"))) {
        const char *what = field(&line);
        if (!strcmp(what, "players")) out->players = atoi(field(&line));
        else if (!strcmp(what, "me")) { out->rank = atoi(field(&line)); out->score = atoi(field(&line)); }
        else if (!strcmp(what, "row") && out->rows < TOP_ROWS) {
            top_row *r = &out->row[out->rows++];
            r->rank = atoi(field(&line));
            r->score = atoi(field(&line));
            r->combo = atoi(field(&line));
            r->grade = atoi(field(&line));
            r->mine = atoi(field(&line));
            snprintf(r->name, sizeof r->name, "%s", field(&line));
        }
    }
    pool_out(pool);
    return ok;
}

int score_keep(score *list, int *n, int room, const score *s) {
    for (int i = 0; i < *n; i++) {
        if (list[i].song != s->song || list[i].level != s->level) continue;
        if (list[i].score >= s->score) return 0;
        list[i] = *s;
        return 1;
    }
    if (*n == room) return 0;
    list[(*n)++] = *s;
    return 1;
}
