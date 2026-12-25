/* sceMpeg on a console. console/tools/convert.c has made the movie what its processor can play: behind the PSMF header,
 * which the game still reads, are units one after another, 'V' a picture (Cinepak) and 'A' 2048 samples (as in atrac.c),
 * each with eight bytes before it: the letter, three of nothing, its size.   The calls' order is psprecomp's mpeg.c's. */
#include "gfx.h"
#include "rt.h"
#include <psprecomp/hle.h>
#include <stdlib.h>
#include <string.h>

#define PACKET 2048u
#define NO_DATA 0x80618001u
#define INVALID 0x806101FEu
#define UNITS 256
/* What is read ahead, in one piece of memory that the units go round: a PS2 has no room for the five seconds the game's
 * ring would like, nor for a thousand pieces that come and go. As much of MOST as there is. */
#define MOST 0x80000u
#define UNIT_MOST 0x8000u       /* console/tools/convert.c sees to it */
#define ES_SIZE 2112u
#define OUT_SIZE 8192u

typedef struct { uint8_t *data; uint32_t size, number, end; } unit;     /* end: how far all of it had come round, up to and with this one */
typedef struct { unit u[UNITS]; uint32_t head, count, number; } queue;
/* The picture as it is kept: for the PSP's memory, or on a 3DS as its graphics chip wants a texture, 5650 in tiles of
 * 8x8 whose pixels go by twos in each direction. A Cinepak block is then sixteen pixels in a row. */
#if defined(__3DS__) || defined(_EE)        /* a PS2's: 5551, red lowest, row after row */
typedef uint16_t pixel;
#else
typedef uint32_t pixel;
#endif
/* A codebook entry: four pixels, or for a V1 block the same as four 2x2 areas. */
typedef struct { pixel p[4]; } code;
static struct {
    int open;
    queue video, audio;
    uint8_t head[8];
    uint32_t head_n;
    unit now;                   /* the unit whose bytes are coming */
    uint32_t got, decoded;
    uint8_t *held;
    uint32_t size, in;          /* of that memory, and how much was ever taken of it, with what a turn left over */
    pixel *picture;
    code v1[2][256], v4[2][256];
} M;

static uint32_t turn(uint32_t size) { return (size + 63) & ~63u; }
static void pop(queue *q) {
    q->head = (q->head + 1) % UNITS;
    q->count--;
}
static unit *front(queue *q) { return M.open && q->count ? &q->u[q->head] : NULL; }
static void clear(void) {
    while (M.video.count) pop(&M.video);
    while (M.audio.count) pop(&M.audio);
    M.head_n = M.got = 0;
}
/* The sound goes a little ahead of its pictures, so either of the two may be what is oldest. */
static uint32_t left(void) {
    if (!M.held) return 0;
    uint32_t used = M.head_n == 8 ? M.in - M.now.end + turn(M.now.size) : 0;
    const queue *const both[2] = { &M.video, &M.audio };
    for (int i = 0; i < 2; i++) if (both[i]->count) {
        const unit *u = &both[i]->u[both[i]->head];
        const uint32_t k = M.in - u->end + turn(u->size);
        if (k > used) used = k;
    }
    return used < M.size ? M.size - used : 0;
}
static void place(unit *u) {
    const uint32_t size = turn(u->size), at = M.in % M.size, skip = at + size > M.size ? M.size - at : 0;
    u->data = left() >= skip + size ? M.held + (skip ? 0 : at) : NULL;
    if (u->data) M.in += skip + size;
    u->end = M.in;
}
static void feed(const uint8_t *p, uint32_t n) {
    while (n) {
        if (M.head_n < 8) {
            M.head[M.head_n++] = *p++;
            n--;
            if (M.head_n < 8) continue;
            memcpy(&M.now.size, M.head + 4, 4);
            M.got = 0;
            if ((M.head[0] != 'V' && M.head[0] != 'A') || !M.now.size || M.now.size > UNIT_MOST) { M.head_n = 0; return; }   /* the filling at the end */
            M.head_n = 0;       /* not yet one that is there */
            place(&M.now);
            M.head_n = 8;
            continue;
        }
        const uint32_t k = n < M.now.size - M.got ? n : M.now.size - M.got;
        if (M.now.data) memcpy(M.now.data + M.got, p, k);
        p += k;
        n -= k;
        if ((M.got += k) < M.now.size) return;
        queue *q = M.head[0] == 'V' ? &M.video : &M.audio;
        M.now.number = q->number++;
        if (M.now.data && q->count < UNITS) q->u[(q->head + q->count++) % UNITS] = M.now;
        M.head_n = 0;
    }
}

/* ---- Cinepak ---- */
static uint32_t clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
#ifdef __3DS__
static pixel rgb(int y, int u, int v) { return (pixel)(clamp(y + 2 * v) >> 3 << 11 | clamp(y - (u >> 1) - v) >> 2 << 5 | clamp(y + 2 * u) >> 3); }
#elif defined(_EE)
static pixel rgb(int y, int u, int v) { return (pixel)(0x8000u | clamp(y + 2 * u) >> 3 << 10 | clamp(y - (u >> 1) - v) >> 3 << 5 | clamp(y + 2 * v) >> 3); }
#else
static pixel rgb(int y, int u, int v) { return 0xFF000000u | clamp(y + 2 * u) << 16 | clamp(y - (u >> 1) - v) << 8 | clamp(y + 2 * v); }
#endif
static void codebook(code *b, uint32_t id, const uint8_t *p, const uint8_t *end) {
    const int gray = id & 4, some = id & 1;
    uint32_t mask = 0, bits = 0;
    for (int i = 0; i < 256; i++) {
        if (some) {
            if (!bits) { if (end - p < 4) return; mask = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; p += 4; bits = 32; }
            const uint32_t on = mask >> --bits & 1;
            if (!on) continue;
        }
        if (end - p < (gray ? 4 : 6)) return;
        const int u = gray ? 0 : (int8_t)p[4], v = gray ? 0 : (int8_t)p[5];
        for (int k = 0; k < 4; k++) b[i].p[k] = rgb(p[k], u, v);
        p += gray ? 4 : 6;
    }
}
static void vectors(const code *v1, const code *v4, uint32_t id, const uint8_t *p, const uint8_t *end, uint32_t y0, uint32_t y1) {
    uint32_t mask = 0, bits = 0;
#define BIT(to) do { if (!bits) { if (end - p < 4) return; mask = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; p += 4; bits = 32; } to = mask >> --bits & 1; } while (0)
    for (uint32_t y = y0; y + 4 <= y1; y += 4) for (uint32_t x = 0; x < 480; x += 4) {
        uint32_t on = 1, four = 0;
        if (id & 1) { BIT(on); if (!on) continue; }
        if (!(id & 2)) BIT(four);
#ifdef __3DS__
        pixel *o = M.picture + (y >> 3) * (480 * 8) + (x >> 3) * 64 + (y & 4) * 8 + (x & 4) * 4;
        if (four) {
            if (end - p < 4) return;
            for (int i = 0; i < 4; i++) memcpy(o + i * 4, v4[*p++].p, 8);
        } else {
            if (end - p < 1) return;
            const pixel *a = v1[*p++].p;
            uint32_t *w = (uint32_t *)o;
            for (int i = 0; i < 4; i++, w += 2) w[0] = w[1] = a[i] * 0x10001u;
        }
#else
        pixel *o = M.picture + y * 480 + x;
        if (four) {
            if (end - p < 4) return;
            const pixel *a = v4[p[0]].p, *b = v4[p[1]].p, *c = v4[p[2]].p, *d = v4[p[3]].p;
            p += 4;
            o[0] = a[0]; o[1] = a[1]; o[2] = b[0]; o[3] = b[1]; o += 480;
            o[0] = a[2]; o[1] = a[3]; o[2] = b[2]; o[3] = b[3]; o += 480;
            o[0] = c[0]; o[1] = c[1]; o[2] = d[0]; o[3] = d[1]; o += 480;
            o[0] = c[2]; o[1] = c[3]; o[2] = d[2]; o[3] = d[3];
        } else {
            if (end - p < 1) return;
            const pixel *a = v1[*p++].p;
            o[0] = o[1] = o[480] = o[481] = a[0]; o[2] = o[3] = o[482] = o[483] = a[1]; o += 960;
            o[0] = o[1] = o[480] = o[481] = a[2]; o[2] = o[3] = o[482] = o[483] = a[3];
        }
#endif
    }
#undef BIT
}
static void picture(const uint8_t *p, uint32_t size) {
    if (!M.picture && !(M.picture = calloc(480 * 272, sizeof(pixel)))) return;
    const uint8_t *end = p + size;
    if (size < 10) return;
    const uint32_t alone = !(p[0] & 1), strips = (uint32_t)p[8] << 8 | p[9];
    uint32_t top = 0;
    p += 10;
    for (uint32_t s = 0; s < strips && s < 2 && end - p >= 12; s++) {
        const uint32_t n = (uint32_t)p[1] << 16 | p[2] << 8 | p[3], a = (uint32_t)p[4] << 8 | p[5], b = (uint32_t)p[8] << 8 | p[9];
        const uint32_t y0 = a ? a : top, y1 = a ? b : top + b;
        if (n < 12 || n > (uint32_t)(end - p) || y1 > 272) return;
        if (s && alone) { memcpy(M.v1[s], M.v1[s - 1], sizeof M.v1[s]); memcpy(M.v4[s], M.v4[s - 1], sizeof M.v4[s]); }
        const uint8_t *stop = p + n, *c = p + 12;
        while (stop - c >= 4) {
            const uint32_t k = (uint32_t)c[1] << 16 | c[2] << 8 | c[3];
            if (k < 4 || k > (uint32_t)(stop - c)) break;
            if ((c[0] & 0xF0) == 0x20) codebook(c[0] & 2 ? M.v1[s] : M.v4[s], c[0], c + 4, c + k);
            else if ((c[0] & 0xF0) == 0x30) vectors(M.v1[s], M.v4[s], c[0], c + 4, c + k, y0, y1);
            c += k;
        }
        top = y1;
        p = stop;
    }
}

/* ---- the calls ---- */
static void zero(void) { psp_ret(0); }
static void hle_QueryMemSize(void) { psp_ret(0x10000); }
static void hle_RingMemSize(void) { psp_ret(psp_arg(0) * (104 + PACKET)); }
static void hle_RingConstruct(void) {       /* (ring, packets, data, size, callback, argument) */
    const uint32_t n = psp_arg(1), v[11] = { n, 0, 0, n, PACKET, psp_arg(2), psp_arg(4), psp_arg(5), psp_arg(2) + n * PACKET, 0, 0 };
    psp_mem_write_block(psp_arg(0), v, sizeof v);
    psp_ret(0);
}
static void hle_RingPut(void) {
    const uint32_t r = psp_arg(0), packets = psp_read32(r), data = psp_read32(r + 20), fn = psp_read32(r + 24), argument = psp_read32(r + 28);
    const uint32_t most = psp_arg(1) < psp_arg(2) ? psp_arg(1) : psp_arg(2);
    uint32_t put = 0;
    while (put < most && packets) {
        const uint32_t at = psp_read32(r + 8) % packets, ask = most - put < packets - at ? most - put : packets - at;
        const int32_t got = (int32_t)rt_call(fn, data + at * PACKET, ask, argument);
        if (got <= 0) break;
        if (M.open) feed(rt_ptr(data + at * PACKET), (uint32_t)got * PACKET);
        psp_write32(r + 8, psp_read32(r + 8) + (uint32_t)got);
        put += (uint32_t)got;
        if ((uint32_t)got < ask) break;
    }
    psp_ret(put);
}
static void hle_RingAvailable(void) {
    const uint32_t r = psp_arg(0), packets = psp_read32(r), free_now = left(), spare = 3 * UNIT_MOST;      /* for a turn's leftover, a last unit begun, and rounding */
    const uint32_t room = !M.held ? packets : free_now > spare ? (free_now - spare) / PACKET : 0;
    const uint32_t n = M.video.count > UNITS / 2 || M.audio.count > UNITS / 2 ? 0 : room < packets ? room : packets;
    psp_write32(r + 12, n);
    psp_ret(n);
}
static void hle_Delete(void) { rt_wait_list(); gfx_movie(0, NULL); clear(); free(M.held); free(M.picture); memset(&M, 0, sizeof M); psp_ret(0); }
static void hle_Create(void) {
    hle_Delete();
    M.open = 1;
    for (M.size = MOST; !(M.held = malloc(M.size)) && M.size > 6 * UNIT_MOST; M.size -= UNIT_MOST) {}
    psp_write32(psp_arg(0), psp_arg(1) + 0x30);
    if (psp_arg(3)) psp_write32(psp_arg(3) + 40, psp_arg(0));
    psp_ret(0);
}
static uint32_t be32(uint32_t a) { return (uint32_t)psp_read8(a) << 24 | psp_read8(a + 1) << 16 | psp_read8(a + 2) << 8 | psp_read8(a + 3); }
static void header(uint32_t at, uint32_t field, uint32_t out) {
    if (psp_read32(at) != 0x464D5350u) { psp_ret(INVALID); return; }
    psp_write32(out, be32(at + field));
    psp_ret(0);
}
static void hle_StreamOffset(void) { header(psp_arg(1), 8, psp_arg(2)); }
static void hle_StreamSize(void) { header(psp_arg(0), 12, psp_arg(1)); }
static void hle_RegistStream(void) { psp_ret(0x34340000u | (psp_arg(1) & 0xFF) << 8 | (psp_arg(2) & 0xFF)); }
static void hle_MallocEs(void) { psp_ret(1); }
static void hle_AtracEsSize(void) {
    if (psp_arg(1)) psp_write32(psp_arg(1), ES_SIZE);
    if (psp_arg(2)) psp_write32(psp_arg(2), OUT_SIZE);
    psp_ret(0);
}
static void write_au(uint32_t au, int64_t t) {
    const uint32_t v[4] = { (uint32_t)(t >> 32), (uint32_t)t, (uint32_t)(t >> 32), (uint32_t)t };
    psp_mem_write_block(au, v, sizeof v);
}
static void hle_InitAu(void) { write_au(psp_arg(2), -1); psp_write32(psp_arg(2) + 16, psp_arg(1)); psp_write32(psp_arg(2) + 20, 0); psp_ret(0); }
static void give(const unit *u, int64_t t, uint32_t attribute) {
    if (!u) { psp_ret(NO_DATA); return; }
    write_au(psp_arg(2), 90000 + t);
    psp_write32(psp_arg(2) + 20, u->size);
    if (psp_arg(3)) psp_write32(psp_arg(3), attribute);
    psp_ret(0);
}
static void hle_GetAvcAu(void) { const unit *u = front(&M.video); give(u, u ? (int64_t)u->number * 3003 : 0, 1); }
static void hle_GetAtracAu(void) { const unit *u = front(&M.audio); give(u, u ? (int64_t)u->number * 2048 * 90000 / 44100 : 0, 0); }
static void hle_AvcDecode(void) {           /* (mpeg, unit, pixels to a row, where the buffer's address is, got one) */
    const uint32_t row = psp_arg(2) ? psp_arg(2) : 512, buffer = psp_arg(3) ? psp_read32(psp_arg(3)) : 0;
    const unit *u = front(&M.video);
    if (u) { if (u->data) picture(u->data, u->size); pop(&M.video); M.decoded++; }
#if defined(__3DS__) || defined(_EE)
    (void)row;
    rt_wait_list();
    if (u && M.picture && buffer) gfx_movie(buffer, M.picture);
#else
    if (u && M.picture && buffer) for (uint32_t y = 0; y < 272; y++) memcpy(rt_ptr(buffer + y * row * 4), M.picture + y * 480, 480 * 4);
#endif
    if (psp_arg(4)) psp_write32(psp_arg(4), u && M.picture);
    psp_ret(0);
}
static void hle_AvcDetail(void) {
    const uint32_t v[9] = { 0, M.decoded, 480, 272, 0, 0, 0, 0, M.picture != NULL };
    psp_mem_write_block(psp_arg(1), v, sizeof v);
    psp_ret(0);
}
static void hle_AvcStop(void) { if (psp_arg(3)) psp_write32(psp_arg(3), 0); psp_ret(0); }
static void hle_AtracDecode(void) {
    int16_t *o = psp_arg(2) ? rt_ptr(psp_arg(2)) : NULL;
    const unit *u = front(&M.audio);
    if (o && u && u->data && u->size >= 2056) adpcm_decode(o, u->data, 2);
    else if (o) memset(o, 0, OUT_SIZE);
    if (u) pop(&M.audio);
    psp_ret(0);
}
static void hle_Flush(void) { clear(); psp_ret(0); }

void movie_register(void) {
    static const struct { uint32_t nid; psp_hle_fn fn; } ALL[] = {
        { 0x682A619B, zero }, { 0x874624D6, zero }, { 0xC132E22F, hle_QueryMemSize }, { 0xD7A29F46, hle_RingMemSize }, { 0x37295ED8, hle_RingConstruct }, { 0x13407F13, zero },
        { 0xB240A59E, hle_RingPut }, { 0xB5F6DC87, hle_RingAvailable }, { 0xD8C5F121, hle_Create }, { 0x606A4649, hle_Delete }, { 0x21FF80E4, hle_StreamOffset },
        { 0x611E9E11, hle_StreamSize }, { 0x42560F23, hle_RegistStream }, { 0x591A4AA2, zero }, { 0xA780CF7E, hle_MallocEs }, { 0xCEB870B1, zero }, { 0xF8DCB679, hle_AtracEsSize },
        { 0x167AFD9E, hle_InitAu }, { 0xFE246728, hle_GetAvcAu }, { 0xE1CE83A7, hle_GetAtracAu }, { 0x0E3C2E9D, hle_AvcDecode }, { 0x0F6C18D7, hle_AvcDetail },
        { 0x740FCCD1, hle_AvcStop }, { 0x4571CC64, zero }, { 0x800C44DF, hle_AtracDecode }, { 0x707B7629, hle_Flush } };
    for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) psp_hle_register(ALL[i].nid, NULL, NULL, ALL[i].fn);
}
