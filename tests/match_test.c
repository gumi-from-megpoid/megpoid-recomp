/* The rules of the versus play, the packing of what is sent, and the graphics test's steps. */
#include "../src/host/match.h"
#include "../src/host/bench.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("match: FAILED at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    match_vote out, v[4] = { { 5, 2 }, { 7, 4 }, { 7, 4 }, { 9, 1 } };
    /* The most votes win, whatever the dice say; those of players who left do not count. */
    for (uint32_t r = 0; r < 1000; r++) { CHECK(match_choose(v, 15, r * 7919, &out)); CHECK(out.song == 7 && out.level == 4); }
    int seen[10] = { 0 }, level[5] = { 0 };
    for (uint32_t r = 0; r < 3000; r++) { CHECK(match_choose(v, 11, r * 2654435761u, &out)); seen[out.song]++; }
    CHECK(seen[5] > 800 && seen[7] > 800 && seen[9] > 800 && seen[5] + seen[7] + seen[9] == 3000);
    v[2].level = 3;
    for (uint32_t r = 0; r < 3000; r++) { match_choose(v, 15, r * 2654435761u, &out); CHECK(out.song == 7); level[out.level]++; }
    CHECK(level[3] > 1200 && level[4] > 1200 && level[3] + level[4] == 3000);
    memset(v, 0, sizeof v);
    CHECK(!match_choose(v, 15, 1, &out));
    v[3] = (match_vote){ 3, 1 };
    CHECK(match_choose(v, 15, 1, &out) && out.song == 3 && !match_choose(v, 7, 1, &out));

    const uint32_t a[4] = { 100, 300, 300, 900 }, none[4] = { 0 };
    CHECK(match_winners(a, 15) == 8 && match_winners(a, 7) == 6 && match_winners(a, 1) == 1 && match_winners(none, 15) == 0);
    CHECK(match_rank(a, 15, 3) == 1 && match_rank(a, 15, 1) == 2 && match_rank(a, 15, 2) == 2 && match_rank(a, 15, 0) == 4 && match_rank(a, 7, 1) == 1);

    static match_table t, u;
    match_add(&t, (match_vote){ 7, 2 }, a, 15);
    const uint32_t b[4] = { 500, 100, 0, 50 };
    match_add(&t, (match_vote){ 7, 4 }, b, 7);
    match_add(&t, (match_vote){ 9, 1 }, b, 3);
    CHECK(t.rounds == 3 && t.songs == 2 && t.total[0] == 1100 && t.total[1] == 500 && t.total[2] == 300 && t.total[3] == 900);
    CHECK(t.wins[0] == 2 && t.wins[1] == 0 && t.wins[3] == 1);
    CHECK(t.song[0].best[0] == 500 && t.song[0].level[0] == 4 && t.song[0].best[1] == 300 && t.song[0].level[1] == 2 && t.song[0].best[3] == 900);
    CHECK(t.song[1].level[2] == 0);
    for (int i = 0; i < t.songs; i++) match_put(&u, &t.song[i]);
    match_put(&u, &t.song[0]);
    CHECK(u.songs == 2 && !memcmp(u.song, t.song, sizeof t.song));
    match_forget(&t, 0);
    CHECK(!t.total[0] && !t.wins[0] && !t.song[0].best[0] && t.song[0].best[1] == 300);

    uint8_t notes[400], packed[MATCH_NOTES / 2];
    for (int i = 0; i < 400; i++) notes[i] = (uint8_t)(i * 7 % 13);
    match_pack(notes, 300, packed, 400);
    for (int i = 0; i < 100; i++) CHECK(match_note(packed, 300, 300 + i) == notes[300 + i]);
    CHECK(match_note(packed, 300, 299) == 1 && match_note(packed, 300, 400) == 0 && match_note(packed, 300, 9999) == 0);

    CHECK(match_key(12, "x") == 12 && match_key(101, "a") == match_key(140, "a") && match_key(101, "a") != match_key(101, "b") && match_key(101, "a") >> 31);

    /* Each step up is more work or better, and nothing is asked that no chip holds. */
    const int size[][2] = { { 960, 544 }, { 1920, 1080 }, { 3456, 2234 }, { 5120, 2880 }, { 7680, 4320 }, { 480, 272 } };
    for (int k = 0; k < 6; k++) {
        bench_step s[BENCH_STEPS];
        const int n = bench_steps(size[k][0], size[k][1], s);
        CHECK(n >= 3 && n <= BENCH_STEPS && s[n - 1].resolution == 0);
        for (int i = 0; i < n; i++) CHECK(s[i].samples <= 140 && s[i].msaa < 4 && (!s[i].resolution || s[i].resolution * 480 < size[k][0]));
    }
    CHECK(bench_fits(0.004, 0.006, 1 / 120.0) && !bench_fits(0.006, 0.006, 1 / 120.0) && !bench_fits(0.002, 0.0083, 1 / 120.0) && bench_fits(0.006, 0.006, 1 / 60.0));
    printf("match: passed\n");
    return 0;
}
