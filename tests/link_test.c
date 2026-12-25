/* Four copies of link.c, as processes of their own, play together over a line as bad as asked:
 *   link_test <delay ms> <jitter ms> <loss %>     each way */
#include "../src/host/link.h"

#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static void rest(int ms) { usleep((unsigned)ms * 1000); }
#define UNTIL(what, ms) do { const double end_ = now() + (ms); while (!(what)) { if (now() > end_) { fprintf(stderr, "%s: never: %s\n", who, #what); exit(1); } rest(2); } } while (0)

typedef struct { int number; double at; } note;
static char who[16];
static double delay, jitter, loss;

/* Everybody writes a number ten times a second, and once a word that must arrive. */
static void play(double ms, int others) {
    double sum = 0, worst = 0, clock_worst = 0;
    int came = 0, last[LINK_PLAYERS] = { 0 }, words = 0, number = 0;
    const int me = link_me();
    const double start = now();
    note word = { 1000 + me, now() };
    link_put(LINK_OF(me, 1), &word, sizeof word);
    for (double next = start; now() < start + ms; rest(1)) {
        if (now() >= next && now() < start + ms - 1500) {
            note n = { ++number, now() };
            link_put(LINK_OF(me, 0), &n, sizeof n);
            link_flush();
            next += 100;
        }
        int r; uint8_t d[LINK_RECORD];
        while (link_take(&r, d)) {
            note n;
            memcpy(&n, d, sizeof n);
            if (r < LINK_SHARED) continue;
            const int from = (r - LINK_SHARED) / LINK_OWN;
            assert(from != me);
            if ((r - LINK_SHARED) % LINK_OWN == 1) { assert(n.number == 1000 + from); words++; continue; }
            assert(n.number > last[from]);              /* never an old one after a new one */
            last[from] = n.number;
            sum += now() - n.at;
            worst = fmax(worst, now() - n.at);
            came++;
        }
        if (now() > start + 2000) clock_worst = fmax(clock_worst, fabs(link_time() - now()));
    }
    assert(words == others);
    for (int i = 0; i < LINK_PLAYERS; i++) if (i != me && last[i]) assert(last[i] >= number - 1);
    printf("%s: %d notes, %.0f ms on average, %.0f at worst; clock off by %.1f; ping %d, quality %d\n", who, came, sum / came, worst,
           clock_worst, link_ping(me ? 0 : 1), link_quality(me ? 0 : 1));
    fflush(stdout);
    assert(clock_worst < 3 + jitter);
}

static uint32_t find(uint32_t mark) {
    link_room r[16];
    uint32_t about;
    const int n = link_rooms(r, 16);
    for (int i = 0; i < n; i++) { memcpy(&about, r[i].about, 4); if (about == mark) return r[i].id; }
    return 0;
}

static void guest(int i, uint32_t mark, const char *code) {
    uint32_t id;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    snprintf(who, sizeof who, "guest %d", i);
    assert(link_look(i == 1 ? code : "") == 0);
    UNTIL(id = find(mark), 6000 + 20 * delay);
    link_join(id);
    if (i == 4) { UNTIL(link_now() == LINK_REFUSED, 8000 + 20 * delay); link_leave(); return; }
    UNTIL(link_now() == LINK_GUEST, 8000 + 20 * delay);
    UNTIL(link_there() == 0xF, 12000 + 20 * delay);
    int r; uint8_t d[LINK_RECORD];
    play(8000, 3);
    if (i == 2) { link_leave(); return; }
    UNTIL(link_there() == (0xF & ~(1u << link_me()) & link_there() ? link_there() : 0), 10);
    UNTIL(__builtin_popcount(link_there()) == 3, 20000);
    while (link_take(&r, d)) { }
    UNTIL(link_now() == LINK_LOST, 20000);              /* the host goes */
    link_leave();
}

int main(int argc, char **argv) {
    assert(argc == 4);
    delay = atof(argv[1]); jitter = atof(argv[2]); loss = atof(argv[3]);
    char sim[64], code[LINK_CODE] = "";
    snprintf(sim, sizeof sim, "%s %s %s", argv[1], argv[2], argv[3]);
    setenv("MEGPOID_NET_SIM", sim, 1);
    setenv("MEGPOID_NET_OFFLINE", "1", 1);
    snprintf(who, sizeof who, "host");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    const uint32_t mark = arc4random();
    int to[4][2];
    pid_t child[4];
    /* The children first: no process has a thread yet. */
    for (int i = 0; i < 4; i++) {
        assert(pipe(to[i]) == 0);
        if (!(child[i] = fork())) {
            srand48(getpid());
            assert(read(to[i][0], code, sizeof code) == sizeof code);
            guest(i + 1, mark, code);
            exit(0);
        }
    }
    assert(!link_code_ok("") && !link_code_ok("AAAAA-AAAAA-AAAAA-AAAAA"));
    assert(link_host(&mark, 4) == 0);
    UNTIL((link_code(code), *code), 4000);
    assert(link_code_ok(code));
    for (char *c = code; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    assert(link_code_ok(code));
    /* Of all wrong letters in one place the check finds about 15 in 16. */
    const char right = code[3];
    int passed = 0;
    for (const char *l = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; *l; l++) { code[3] = *l; passed += link_code_ok(code); }
    assert(passed >= 1 && passed < 10);
    code[3] = right;
    link_code(code);
    assert(link_reach("00000") == 0);
    for (int i = 0; i < 3; i++) assert(write(to[i][1], code, sizeof code) == sizeof code);
    UNTIL(link_there() == 0xF, 25000);
    assert(write(to[3][1], code, sizeof code) == sizeof code);       /* one too many */
    play(8000, 3);
    UNTIL(__builtin_popcount(link_there()) == 3, 20000);
    rest(500 + 4 * (int)delay);
    int failed = 0, s;
    waitpid(child[3], &s, 0);
    failed |= s;
    link_leave();
    for (int i = 0; i < 3; i++) { waitpid(child[i], &s, 0); failed |= s; }
    printf("link %s: %s\n", sim, failed ? "FAILED" : "ok");
    return failed != 0;
}
