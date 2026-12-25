/* The lines between the game and the server of the online ranking (src/host/scores_text.c). */
#include "../src/host/scores.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const score a = { .song = 7, .level = 2, .score = 20000, .combo = 40, .count = { 5, 4, 3, 2, 1 }, .grade = 3 };
    score b = a, got;
    char line[512];
    int n = score_write(&a, line, sizeof line);
    assert(n && !strcmp(line, "score\t7\t2\t20000\t40\t5\t4\t3\t2\t1\t3\t\n"));
    line[n - 1] = 0;
    assert(score_read(line, &got) && got.song == 7 && got.level == 2 && got.score == 20000 && got.combo == 40 && got.count[4] == 1 && got.grade == 3 && !*got.title);
    b.song = 0x80000001u;
    snprintf(b.title, sizeof b.title, "メグメグ☆ファイアー");
    n = score_write(&b, line, sizeof line);
    line[n - 1] = 0;
    assert(score_read(line, &got) && got.song == b.song && !strcmp(got.title, b.title));
    assert(!score_write(&a, line, 10));                                         /* no room: nothing, not half of it */
    static const char *const BAD[] = { "", "score", "score\t0\t1\t5", "score\t1\t0\t5", "score\t1\t5\t5", "score\t1\t1\t0", "other\t1\t1\t5", "\t\t\t\t" };
    for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) assert(!score_read(BAD[i], &got));

    /* Only a chart's best is kept. */
    score list[2];
    int kept = 0;
    assert(score_keep(list, &kept, 2, &a) && kept == 1 && !score_keep(list, &kept, 2, &a));
    b = a; b.score = 100;   assert(!score_keep(list, &kept, 2, &b) && list[0].score == 20000);
    b.score = 25000;        assert(score_keep(list, &kept, 2, &b) && kept == 1 && list[0].score == 25000);
    b.level = 3;            assert(score_keep(list, &kept, 2, &b) && kept == 2);
    b.level = 4;            assert(!score_keep(list, &kept, 2, &b) && kept == 2);

    static top_list top;
    assert(top_read("ok\nplayers\t120\nme\t3\t28000\nrow\t1\t30000\t99\t0\t0\tAnna\nrow\t3\t28000\t42\t2\t1\tめぐ\nlater\tx\n", &top));
    assert(top.players == 120 && top.rank == 3 && top.score == 28000 && top.rows == 2 && top.row[1].mine && !strcmp(top.row[1].name, "めぐ"));
    assert(top_read("ok\n", &top) && !top.rows && !top.rank && !top.players);
    assert(!top_read("", &top) && !top_read("<html>\nrow\t1\t2", &top) && !top.rows);
    static char many[TOP_ROWS * 64];
    strcpy(many, "ok\n");
    for (int i = 0; i < TOP_ROWS + 9; i++) sprintf(many + strlen(many), "row\t%d\t1\t1\t1\t0\tA name that is far too long\n", i + 1);
    assert(top_read(many, &top) && top.rows == TOP_ROWS && strlen(top.row[0].name) < sizeof top.row[0].name);
    puts("scores: ok");
    return 0;
}
