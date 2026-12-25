/* The sound mixer's fast way against the plain one: the same calls to both, and every sample has to be the same.
 *   cc -O2 -DSAS_TEST -Ithird_party/psprecomp/include -o build/sas_test tests/sas_test.c && build/sas_test */
#include "../src/host/sas.c"
#include <time.h>
static uint8_t g_ram[1 << 20];
#define MEM(a) (g_ram + ((a) & 0xFFFFF))
__typeof__(psp_cpu) psp_cpu;
void psp_hle_register(uint32_t n, const char *l, const char *k, psp_hle_fn f) { (void)n; (void)l; (void)k; (void)f; }
void *psp_mem_ptr(uint32_t a, uint32_t s) { (void)s; return MEM(a); }
uint16_t (psp_read16)(uint32_t a) { return *(uint16_t *)MEM(a); }
void (psp_write32)(uint32_t a, uint32_t v) { *(uint32_t *)MEM(a) = v; }
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static struct { voice v[VOICES]; int type, wet, dry, half; int16_t line[LINE]; uint32_t line_at; int32_t in[2], out[2], was[2], send[2], reg[REGS]; uint64_t nonzero; } A, B;
#define EACH(X) X(v, g_v) X(line, g_line) X(in, g_in) X(out, g_out) X(was, g_was) X(send, g_send) X(reg, g_reg)
#define ONE(X) X(type, g_type) X(wet, g_wet) X(dry, g_dry) X(half, g_half) X(line_at, g_line_at) X(nonzero, g_nonzero)
static void keep(void *to) { __typeof__(A) *t = to;
#define X(a, b) memcpy(t->a, b, sizeof b);
    EACH(X)
#undef X
#define X(a, b) t->a = b;
    ONE(X)
#undef X
}
static void back(void *from) { __typeof__(A) *t = from;
#define X(a, b) memcpy(b, t->a, sizeof b);
    EACH(X)
#undef X
#define X(a, b) b = t->a;
    ONE(X)
#undef X
}
int main(void) {
    static int16_t first[MAX_GRAIN * 4], there[MAX_GRAIN * 4];
    double took[2] = { 0, 0 };
    long mixes = 0, sounded = 0;
    for (int round = 0; round < 3000; round++) {
        psp_sas_reset();
        g_mode = rnd() % 8 == 0;
        g_grain = 64 << rnd() % 5;
        for (uint32_t i = 0; i < sizeof g_ram; i++) if (round % 50 == 0) g_ram[i] = (uint8_t)rnd();
        if (round % 50 == 0) for (uint32_t i = 1; i < sizeof g_ram; i += 16) g_ram[i] = rnd() % 40 ? 0 : (uint8_t)(rnd() % 8);
        if (rnd() % 3 == 0) { reverb_type((int)(rnd() % REV_TYPES)); g_wet = rnd() & 1; g_dry = rnd() % 5 != 0; g_send[0] = g_send[1] = 0xC00; }
        for (int i = 0; i < VOICES; i++) {
            voice *v = &g_v[i];
            if (rnd() % 3) continue;
            source(v, rnd() % 6 ? SRC_ADPCM : rnd() % 3 ? SRC_PCM : SRC_NOISE, (rnd() & 0x7FFF0), 16 * (1 + rnd() % 2000), rnd() % 3 ? 0 : v->source == SRC_PCM ? -1 : 1);
            if (v->source == SRC_NOISE) { v->noise_shift = rnd() & 15; v->noise_step = 4 + (rnd() & 3); }
            v->pitch = rnd() % 3 ? 0x1000 : rnd() & 0x7FFF;
            for (int c = 0; c < 4; c++) v->vol[c] = rnd() % 4 ? (int32_t)(rnd() % 0x2001) - 0x800 : 0;
            for (int p = 0; p < 4; p++) { v->mode[p] = (int)(rnd() % 6); v->rate[p] = rnd() % 4 ? (int32_t)(rnd() >> (1 + rnd() % 24)) : 0; }
            if (rnd() % 2) { v->mode[PH_SUSTAIN] = LINEAR_UP; v->sustain = FULL - 1; v->rate[PH_ATTACK] = FULL / 8; v->mode[PH_ATTACK] = LINEAR_UP; }      /* as the game has it */
            else
            v->sustain = (int32_t)(rnd() & 0x3FFFFFFF);
            psp_cpu.r[5] = (uint32_t)i;
            hle_SetKeyOn();
        }
        for (int m = 0; m < 12; m++) {
            if (m == 7) for (int i = 0; i < VOICES; i += 2) if (g_v[i].on) g_v[i].phase = PH_RELEASE;
            const int32_t held[2] = { rnd() % 2 ? 0x1000 : (int32_t)(rnd() % 0x9000), 0x1000 };
            const int with = rnd() % 4 != 0;
            for (uint32_t i = 0; i < g_grain * 4; i++) there[i] = (int16_t)rnd();
            keep(&A);
            for (int plain = 1; plain >= 0; plain--) {
                sas_plain = plain;
                back(&A);
                memcpy(MEM(0xF0000), there, sizeof there);
                const clock_t t = clock();
                render(0xF0000, with ? held : NULL);
                took[plain] += (double)(clock() - t);
                if (plain) { memcpy(first, MEM(0xF0000), sizeof first); keep(&B); }
            }
            if (memcmp(first, MEM(0xF0000), sizeof first)) { printf("round %d mix %d: another sound\n", round, m); return 1; }
            for (int i = 0; i < VOICES; i++) if (memcmp(&B.v[i], &g_v[i], sizeof(voice))) { printf("round %d mix %d: voice %d is left another\n", round, m, i); return 1; }
            if (B.nonzero != g_nonzero || memcmp(B.line, g_line, sizeof g_line)) { printf("round %d mix %d: the rest differs\n", round, m); return 1; }
            mixes++;
            sounded += B.nonzero != A.nonzero;
        }
    }
    printf("sas: %ld mixes, %ld with sound, all the same; the fast way takes %.0f%% of the time here\n", mixes, sounded, 100 * took[0] / took[1]);
    return 0;
}
