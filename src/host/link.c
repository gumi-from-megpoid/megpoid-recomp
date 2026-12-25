#include "link.h"

#include "../port/crypt.h"
#include "../port/net.h"
#include "../port/port.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PORT = 37620, PORTS = 8 };       /* the host's: one for each copy on the same computer */
enum { SECRET = 6, PACKET = 1200, HEAD = 16, SEAL = 8, ROOMS = 16, WAYS = 6 };
enum { ASK = 1, ROOM, JOIN, SLOT, STATE, BYE, KNOCK };
enum { FULL = 0xFE, CLOSED = 0xFF };
#define VERSION 1

/* Seconds. */
#define BEAT       0.2                  /* a packet at least this often, */
#define GONE       12.0                 /* and somebody of whom there was none for this long has left */
#define TRY        0.1                  /* knocking on a door */
#define STUN_AGAIN 20.0                 /* a router forgets a way that is not used */
#define CODE_WAIT  3.0                  /* for the router and the servers to answer */

typedef struct { uint32_t ip; uint16_t port; } address;     /* both as they are in a packet */
typedef struct { uint8_t secret[SECRET], cipher[16], seal[32]; uint32_t tag; } key;

typedef struct {
    int used, there;
    uint32_t instance;                  /* theirs */
    uint16_t out, in;                   /* the numbers of the last packet to them and from them */
    uint32_t before;                    /* which of the 32 before that came */
    address at;
    double heard, sent, changed, best_at;
    int again;                          /* times a change was sent */
    int answer;                         /* something came that they should know has come */
    uint32_t echo; double echo_at;      /* their clock in the newest packet, and when it came */
    double rtt, best;                   /* smoothed; the smallest of late */
    int expected, came; double loss, joined;
    uint16_t got[LINK_RECORDS], has[LINK_RECORDS];
} peer;

typedef struct {
    key k;
    int used, known;                    /* it has answered */
    address way[WAYS]; int ways, good;
    double heard, tried;
    link_room room;
} found;

static struct {
    link_state state;
    int socket, me, open, running;
    bell bell;
    uint32_t instance, out;
    uint8_t about[LINK_ABOUT];
    key k;
    peer peers[LINK_PLAYERS];           /* the host's: by slot. A guest's host is 0 */
    unsigned there;
    int8_t quality[LINK_PLAYERS]; int16_t ping[LINK_PLAYERS];
    struct { uint8_t data[LINK_RECORD]; int size, fresh; uint16_t version; } record[LINK_RECORDS];
    found rooms[ROOMS]; int target;
    double offset;                      /* the host's clock less this one's */
    double began, looked, stunned;
    address public[2], mapped, knock;   /* as two servers see us; the router's own word; whom to let in */
    double knock_until;
    int coded;
    address code_at;
    uint8_t wanted[SECRET]; int wants;
} g;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;

/* Outlives a room: the addresses of the servers that tell what address one has. */
static const char *const STUN[2][2] = { { "stun.l.google.com", "19302" }, { "stun.cloudflare.com", "3478" } };
static address g_stun[2];
static int g_stun_asked;

static void wake(void) { if (g.running) bell_ring(&g.bell); }
static double now(void) { return now_seconds(); }
static int same(address a, address b) { return a.ip == b.ip && a.port == b.port; }
static double least(double a, double b) { return a < b ? a : b; }
static int offline(void) { return getenv("MEGPOID_NET_OFFLINE") != NULL; }

/* ---- packets --------------------------------------------------------------- */

typedef struct { uint8_t d[PACKET]; int n; } packet;

static void w8(packet *p, unsigned v) { if (p->n < PACKET - SEAL) p->d[p->n++] = (uint8_t)v; }
static void w16(packet *p, unsigned v) { w8(p, v); w8(p, v >> 8); }
static void w32(packet *p, uint32_t v) { w16(p, v & 0xFFFF); w16(p, v >> 16); }
static void w64(packet *p, uint64_t v) { w32(p, (uint32_t)v); w32(p, (uint32_t)(v >> 32)); }
static void wn(packet *p, const void *d, int n) { for (int i = 0; i < n; i++) w8(p, ((const uint8_t *)d)[i]); }

typedef struct { const uint8_t *d; int n, at, bad; } reader;
static unsigned r8(reader *r) { if (r->at >= r->n) { r->bad = 1; return 0; } return r->d[r->at++]; }
static unsigned r16(reader *r) { const unsigned a = r8(r); return a | r8(r) << 8; }
static uint32_t r32(reader *r) { const uint32_t a = r16(r); return a | (uint32_t)r16(r) << 16; }
static uint64_t r64(reader *r) { const uint64_t a = r32(r); return a | (uint64_t)r32(r) << 32; }
static void rn(reader *r, void *d, int n) { for (int i = 0; i < n; i++) ((uint8_t *)d)[i] = (uint8_t)r8(r); }

static uint32_t at32(const uint8_t *d) { return d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24; }

static void key_make(key *k, const uint8_t secret[SECRET]) {
    uint8_t in[8 + SECRET] = { 'm', 'e', 'g', 'p', 'o', 'i', 'd', 0 }, out[32];
    memcpy(k->secret, secret, SECRET);
    memcpy(in + 8, secret, SECRET);
    crypt_sha256(in, sizeof in, k->seal);
    in[7] = 1;
    crypt_sha256(in, sizeof in, out);
    memcpy(k->cipher, out, 16);
    k->tag = at32(out + 16);
}

/* The head is a packet's number to the cipher too: no two of a sender's are alike. */
static void scramble(const key *k, uint8_t *d, int n) {
    uint8_t iv[16];
    memcpy(iv, d, 16);
    iv[14] = iv[15] = 0;                /* the counter's; the tag, which all have, makes room */
    memcpy(iv + 4, d + 8, 8);
    iv[12] = d[2]; iv[13] = d[3];
    crypt_aes_ctr(k->cipher, iv, d + HEAD, (size_t)(n - HEAD));
}

static void head(packet *p, const key *k, int kind) {
    p->n = 0;
    w8(p, 'M'); w8(p, 'G'); w8(p, (unsigned)kind); w8(p, VERSION);
    w32(p, k->tag); w32(p, g.instance); w32(p, ++g.out);
}

/* A worse line than there is, to test with: MEGPOID_NET_SIM="delay jitter loss", in ms and percent. */
typedef struct late { struct late *next; double at; address to; int n; uint8_t d[]; } late;
static late *g_late;

static void send_now(address to, const uint8_t *d, int n) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = to.port, .sin_addr.s_addr = to.ip };
    sendto(g.socket, (const void *)d, (size_t)n, 0, (struct sockaddr *)&a, sizeof a);
}

static void send_to(address to, const uint8_t *d, int n) {
    static int sim = -1;
    static double delay, jitter, loss;
    if (!to.port) return;
    if (sim < 0) {
        const char *s = getenv("MEGPOID_NET_SIM");
        sim = s && sscanf(s, "%lf %lf %lf", &delay, &jitter, &loss) == 3;
    }
    if (!sim) { send_now(to, d, n); return; }
    if (rand() / (double)RAND_MAX * 100 < loss) return;
    late *l = malloc(sizeof *l + (size_t)n);
    if (!l) return;
    *l = (late){ .at = now() + (delay + rand() / (double)RAND_MAX * jitter) / 1000, .to = to, .n = n };
    memcpy(l->d, d, (size_t)n);
    late **q = &g_late;
    while (*q && (*q)->at <= l->at) q = &(*q)->next;
    l->next = *q;
    *q = l;
}

static void post(packet *p, const key *k, address to) {
    uint8_t mac[32];
    scramble(k, p->d, p->n);
    crypt_hmac(k->seal, 32, p->d, (size_t)p->n, mac);
    memcpy(p->d + p->n, mac, SEAL);
    send_to(to, p->d, p->n + SEAL);
}

static int opened(const key *k, uint8_t *d, int n) {
    uint8_t mac[32];
    int differs = 0;
    crypt_hmac(k->seal, 32, d, (size_t)(n - SEAL), mac);
    for (int i = 0; i < SEAL; i++) differs |= mac[i] ^ d[n - SEAL + i];
    if (differs) return 0;
    scramble(k, d, n - SEAL);
    return 1;
}

/* ---- codes ----------------------------------------------------------------- */

static const char LETTERS[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";    /* none that look like another */

static void encode(const uint8_t *d, int bytes, int letters, char *out) {
    uint8_t sum[32], all[24] = { 0 };
    crypt_sha256(d, (size_t)bytes, sum);
    memcpy(all, d, (size_t)bytes);
    all[bytes] = sum[0];
    for (int i = 0, n = 0; i < letters; i++) {
        unsigned v = 0;
        for (int b = i * 5; b < i * 5 + 5; b++) v = v << 1 | (all[b / 8] >> (7 - b % 8) & 1);
        if (i && i % 5 == 0) out[n++] = '-';
        out[n++] = LETTERS[v];
        out[n] = 0;
    }
}

static int decode(const char *s, uint8_t *d, int bytes, int letters) {
    uint8_t all[24] = { 0 }, sum[32];
    int n = 0;
    for (; *s; s++) {
        char c = *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s;
        if (c == '-' || c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const char *l = strchr(LETTERS, c);
        if (!l || n == letters) return 0;
        for (int b = 0; b < 5; b++) if ((l - LETTERS) >> (4 - b) & 1) all[(n * 5 + b) / 8] |= (uint8_t)(0x80 >> (n * 5 + b) % 8);
        n++;
    }
    if (n != letters) return 0;
    crypt_sha256(all, (size_t)bytes, sum);
    const int spare = letters * 5 - bytes * 8;
    if ((all[bytes] ^ sum[0]) >> (8 - spare)) return 0;
    memcpy(d, all, (size_t)bytes);
    return 1;
}

enum { CODE_BYTES = 6 + SECRET, CODE_LETTERS = 20, REPLY_BYTES = 6, REPLY_LETTERS = 10 };
static void put_address(uint8_t *d, address a) { memcpy(d, &a.ip, 4); memcpy(d + 4, &a.port, 2); }
static address get_address(const uint8_t *d) { address a; memcpy(&a.ip, d, 4); memcpy(&a.port, d + 4, 2); return a; }

int link_code_ok(const char *code) { uint8_t d[CODE_BYTES]; return decode(code, d, CODE_BYTES, CODE_LETTERS); }

/* ---- what address one has -------------------------------------------------- */

static int private_ip(uint32_t ip) {
    const uint32_t a = ntohl(ip);
    return a >> 24 == 10 || a >> 20 == 0xAC1 || a >> 16 == 0xC0A8 || a >> 22 == 0x191 || a >> 24 == 127 || a >> 16 == 0xA9FE || !a;
}

/* This computer's on its own network. */
static uint32_t own_ip(void) {
    uint32_t ip, wide;
    return net_own(&ip, &wide, 1) ? ip : htonl(INADDR_LOOPBACK);
}

static uint16_t own_port(void) {
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    return getsockname(g.socket, (struct sockaddr *)&a, &n) == 0 ? a.sin_port : 0;
}

static void *resolve(void *unused) {
    (void)unused;
    for (int i = 0; i < 2; i++) {
        const struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM };
        struct addrinfo *a;
        if (getaddrinfo(STUN[i][0], STUN[i][1], &want, &a) != 0) continue;
        const struct sockaddr_in *s = (const void *)a->ai_addr;
        pthread_mutex_lock(&g_lock);
        g_stun[i] = (address){ s->sin_addr.s_addr, s->sin_port };
        g.stunned = 0;
        pthread_mutex_unlock(&g_lock);
        freeaddrinfo(a);
    }
    pthread_mutex_lock(&g_lock);
    g_stun_asked = g_stun[0].port || g_stun[1].port;        /* or again the next time */
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

#define COOKIE 0x2112A442u

static void stun_ask(void) {
    for (int i = 0; i < 2; i++) {
        uint8_t d[20] = { 0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42, 'm', 'e', 'g', 'p' };
        memcpy(d + 12, &g.instance, 4);
        d[19] = (uint8_t)i;
        send_to(g_stun[i], d, 20);
    }
}

static int stun_heard(const uint8_t *d, int n) {
    if (n < 20 || d[0] != 1 || d[1] != 1 || memcmp(d + 4, "\x21\x12\xA4\x42", 4) || memcmp(d + 12, &g.instance, 4) || d[19] > 1) return 0;
    for (int at = 20; at + 4 <= n;) {
        const int kind = d[at] << 8 | d[at + 1], size = d[at + 2] << 8 | d[at + 3];
        if (kind == 0x20 && size >= 8 && at + 12 <= n && d[at + 5] == 1) {
            address a;
            memcpy(&a.port, d + at + 6, 2);
            memcpy(&a.ip, d + at + 8, 4);
            a.port ^= htons(COOKIE >> 16);
            a.ip ^= htonl(COOKIE);
            g.public[d[19]] = a;
        }
        at += 4 + (size + 3) / 4 * 4;
    }
    return 1;
}

/* The router was asked to let the others in: it says where. */
static void mapped(uint32_t ip, uint16_t port) {
    pthread_mutex_lock(&g_lock);
    if (g.running && !private_ip(ip)) g.mapped = (address){ ip, port };
    pthread_mutex_unlock(&g_lock);
    wake();
}

static address public_address(void) {
    const address stun = g.public[0].port ? g.public[0] : g.public[1];
    if (g.mapped.port && (!stun.port || stun.ip == g.mapped.ip)) return g.mapped;
    return stun;
}

/* The code stays as it is once the player can have seen it. */
static void settle_code(double t) {
    if (g.coded) return;
    const address a = public_address();
    if (g.mapped.port && a.port) { g.code_at = a; g.coded = 1; }
    else if (offline() || t - g.began > CODE_WAIT) {
        g.code_at = a.port ? a : (address){ own_ip(), own_port() };
        g.coded = 1;
    }
}

/* ---- rooms on this network ------------------------------------------------- */

/* Asked of everybody here, in the clear: whoever is on the same network may come in, as they could to
 * a room on the PSP by being near. */
static const char LOOK[8] = "MGLOOK1", HERE[8] = "MGHERE1";

static void look_around(void) {
    uint32_t to[9] = { htonl(INADDR_LOOPBACK) }, own[8], wide[8];
    const int nets = net_own(own, wide, 8);
    int n = 1;
    for (int i = 0; i < nets; i++) if (wide[i]) to[n++] = wide[i];
    if (offline()) n = 1;
    for (int k = 0; k < n; k++) for (int p = 0; p < PORTS; p++) send_to((address){ to[k], htons((uint16_t)(PORT + p)) }, (const uint8_t *)LOOK, 8);
}

static found *room_with(const uint8_t secret[SECRET]) {
    found *old = NULL;
    for (int i = 0; i < ROOMS; i++) if (g.rooms[i].used && !memcmp(g.rooms[i].k.secret, secret, SECRET)) return &g.rooms[i];
    for (int i = 0; i < ROOMS && !old; i++) if (!g.rooms[i].used) old = &g.rooms[i];
    if (!old) return NULL;
    *old = (found){ .used = 1, .good = -1 };
    key_make(&old->k, secret);
    old->room.id = old->k.tag;
    return old;
}

static void room_way(found *f, address a) {
    for (int i = 0; i < f->ways; i++) if (same(f->way[i], a)) return;
    if (f->ways < WAYS) f->way[f->ways++] = a;
}

/* ---- records --------------------------------------------------------------- */

static int owner(int r) { return r < LINK_SHARED ? 0 : (r - LINK_SHARED) / LINK_OWN; }

/* Which records one sends this peer: a guest their own, the host all that are not that guest's. */
static int mine_for(const peer *p, int r) {
    return g.state == LINK_HOST ? owner(r) != p - g.peers || r < LINK_SHARED : owner(r) == g.me && r >= LINK_SHARED;
}

static int waiting(const peer *p) {
    for (int r = 0; r < LINK_RECORDS; r++) if (mine_for(p, r) && p->has[r] != g.record[r].version) return 1;
    return 0;
}

static void changed(int r) {
    if (!++g.record[r].version) g.record[r].version = 1;        /* 0 is none yet */
    for (int i = 0; i < LINK_PLAYERS; i++) if (g.peers[i].used && mine_for(&g.peers[i], r)) g.peers[i].changed = now(), g.peers[i].again = 0;
}

static void state_send(peer *p, double t) {
    packet o;
    head(&o, &g.k, STATE);
    w32(&o, p->instance);
    w16(&o, ++p->out);
    w32(&o, (uint32_t)(int64_t)(t * 1e6));
    w32(&o, p->echo);
    w32(&o, p->echo_at ? (uint32_t)((t - p->echo_at) * 1e6) : 0xFFFFFFFFu);
    w64(&o, (uint64_t)(t * 1e6));
    w8(&o, g.there);
    w8(&o, (unsigned)g.open);
    for (int i = 0; i < LINK_PLAYERS; i++) { w8(&o, (uint8_t)g.quality[i]); w16(&o, (uint16_t)g.ping[i]); }
    w16(&o, (unsigned)(p->loss * 1000));
    for (int r = 0; r < LINK_RECORDS; r++) w16(&o, p->got[r]);
    for (int r = 0; r < LINK_RECORDS; r++) {
        if (!mine_for(p, r) || p->has[r] == g.record[r].version) continue;
        if (o.n + 4 + g.record[r].size > PACKET - SEAL) break;       /* the next one has the rest */
        w8(&o, (unsigned)r); w8(&o, (unsigned)g.record[r].size); w16(&o, g.record[r].version);
        wn(&o, g.record[r].data, g.record[r].size);
    }
    post(&o, &g.k, p->at);
    p->sent = t;
    p->again++;
    p->answer = 0;
}

/* When this peer is to get the next packet. A change goes out at once, and again soon after in case the
 * first is lost, then at the pace answers can come. */
static double state_due(const peer *p) {
    if (waiting(p)) {
        if (!p->again) return p->changed;
        return p->sent + (p->again < 3 ? 0.02 : fmin(0.25, fmax(0.04, p->rtt * 0.6)));
    }
    if (p->answer) return p->sent + 0.01;
    return p->sent + (p->sent - p->joined < 1 ? 0.05 : BEAT);
}

static void drop(int slot) {
    g.peers[slot] = (peer){ 0 };
    g.there &= ~(1u << slot);
    if (g.state != LINK_HOST) return;
    for (int i = 0; i < LINK_OWN; i++) {
        const int r = LINK_OF(slot, i);
        g.record[r].size = g.record[r].fresh = 0;
        changed(r);
    }
}

/* 0 if this packet came before, or is older than can be told. */
static int count(peer *p, uint16_t n) {
    const int ahead = (int16_t)(n - p->in);
    if (!p->heard) { p->in = n; p->before = 0; p->expected = p->came = 1; return 1; }
    if (ahead <= 0) {
        if (ahead < -31 || !ahead || p->before >> (-ahead - 1) & 1) return 0;
        p->before |= 1u << (-ahead - 1);
        p->came++;
        return 1;
    }
    p->before = ahead > 31 ? 0 : p->before << ahead | 1u << (ahead - 1);
    p->in = n;
    p->expected += ahead;
    p->came++;
    if (p->expected >= 40) {
        const double loss = fmax(0, 1 - (double)p->came / p->expected);
        p->loss += (loss - p->loss) * 0.5;
        p->expected = p->came = 0;
    }
    return 1;
}

static int quality_of(const peer *p, double their_loss) {
    const double q = 100 - 400 * fmax(p->loss, their_loss) - fmax(0, p->rtt * 1000 - 80) / 5;
    return q < 1 ? 1 : (int)q;
}

static void state_heard(peer *p, reader *r, address from, double t) {
    const int slot = (int)(p - g.peers);
    if (r32(r) != g.instance) return;           /* to one who was here before */
    const uint16_t number = (uint16_t)r16(r);
    const int newest = !p->heard || (int16_t)(number - p->in) > 0;
    if (r->bad || !count(p, number)) return;
    const uint32_t theirs = r32(r), echo = r32(r), held = r32(r);
    const double clock = r64(r) / 1e6;
    const unsigned there = r8(r), open = r8(r);
    int8_t quality[LINK_PLAYERS]; int16_t ping[LINK_PLAYERS];
    for (int i = 0; i < LINK_PLAYERS; i++) { quality[i] = (int8_t)r8(r); ping[i] = (int16_t)r16(r); }
    const double loss = r16(r) / 1000.0;
    if (r->bad) return;

    p->heard = t;
    if (newest) {
        p->at = from;                           /* they may have moved to another network */
        p->echo = theirs;
        p->echo_at = t;
    }
    if (held != 0xFFFFFFFFu) {
        const double rtt = (uint32_t)((uint32_t)(int64_t)(t * 1e6) - echo - held) / 1e6;
        if (rtt < 10) {
            p->rtt = p->rtt ? p->rtt + (rtt - p->rtt) * 0.125 : rtt;
            /* The quickest answer tells best what the time is there: it stood in the fewest queues. */
            if (!p->best || rtt <= p->best || t - p->best_at > 15) {
                p->best = rtt;
                p->best_at = t;
                if (g.state == LINK_GUEST) g.offset = clock + rtt / 2 - t;
            }
        }
    }
    if (g.state == LINK_HOST) {
        g.there |= 1u << slot;
        g.quality[slot] = (int8_t)quality_of(p, loss);
        g.ping[slot] = (int16_t)least(p->rtt * 1000, 9999);
    } else if (newest) {
        g.there = there;
        g.open = (int)open;
        memcpy(g.quality, quality, sizeof quality);
        memcpy(g.ping, ping, sizeof ping);
        g.quality[0] = (int8_t)quality_of(p, loss);
        g.ping[0] = (int16_t)least(p->rtt * 1000, 9999);
    }
    for (int i = 0; i < LINK_RECORDS; i++) {
        const uint16_t has = (uint16_t)r16(r);
        if (newest && !r->bad) p->has[i] = has;
    }
    while (r->at < r->n && !r->bad) {
        uint8_t data[LINK_RECORD];
        const unsigned i = r8(r), size = r8(r);
        const uint16_t version = (uint16_t)r16(r);
        if (size > LINK_RECORD) return;
        rn(r, data, (int)size);
        if (r->bad || i >= LINK_RECORDS) return;
        if (g.state == LINK_HOST ? i < LINK_SHARED || owner((int)i) != slot : i >= LINK_SHARED && owner((int)i) == g.me) continue;
        p->answer = 1;
        if (p->got[i] && (int16_t)(version - p->got[i]) <= 0) continue;
        p->got[i] = version;
        memcpy(g.record[i].data, data, size);
        g.record[i].size = (int)size;
        g.record[i].fresh = size > 0;
        if (g.state == LINK_HOST) changed((int)i);
    }
}

/* ---- the thread ------------------------------------------------------------ */

static int players(void) { int n = 0; for (int i = 0; i < LINK_PLAYERS; i++) n += g.there >> i & 1; return n; }

static void slot_send(address to, unsigned slot, uint32_t instance) {
    packet o;
    head(&o, &g.k, SLOT);
    w32(&o, instance);
    w8(&o, slot);
    post(&o, &g.k, to);
}

static void join_heard(uint32_t instance, address from, double t) {
    int slot = 0, free = 0;
    for (int i = 1; i < LINK_PLAYERS; i++) {
        if (g.peers[i].used && g.peers[i].instance == instance) slot = i;
        if (!g.peers[i].used && !free) free = i;
    }
    if (!slot) {
        if (!g.open || !free) { slot_send(from, g.open ? FULL : CLOSED, instance); return; }
        slot = free;
        g.peers[slot] = (peer){ .used = 1, .instance = instance, .at = from, .joined = t, .changed = t };
    }
    slot_send(from, (unsigned)slot, instance);
}

static void heard(uint8_t *d, int n, address from, double t) {
    if (stun_heard(d, n)) return;
    if (n == 8 && !memcmp(d, LOOK, 8)) {
        if (g.state != LINK_HOST || !g.open) return;
        uint8_t o[8 + SECRET];
        memcpy(o, HERE, 8);
        memcpy(o + 8, g.k.secret, SECRET);
        send_to(from, o, sizeof o);
        return;
    }
    if (n == 8 + SECRET && !memcmp(d, HERE, 8)) {
        found *f = g.state == LINK_LOOKING ? room_with(d + 8) : NULL;
        if (f) room_way(f, from);
        return;
    }
    if (n < HEAD + SEAL || d[0] != 'M' || d[1] != 'G' || d[3] != VERSION) return;
    const uint32_t tag = at32(d + 4), instance = at32(d + 8);
    const int kind = d[2];
    if (instance == g.instance) return;
    if (g.state == LINK_LOOKING) {
        for (int i = 0; i < ROOMS; i++) {
            found *f = &g.rooms[i];
            if (kind != ROOM || !f->used || f->k.tag != tag || !opened(&f->k, d, n)) continue;
            reader r = { d, n - SEAL, HEAD, 0 };
            room_way(f, from);
            if (f->good < 0) for (int w = 0; w < f->ways; w++) if (same(f->way[w], from)) f->good = w;
            f->room.players = (int)r8(&r);
            f->room.open = (int)r8(&r);
            rn(&r, f->room.about, LINK_ABOUT);
            f->known = !r.bad;
            f->heard = t;
        }
        return;
    }
    if (tag != g.k.tag || !opened(&g.k, d, n)) return;
    reader r = { d, n - SEAL, HEAD, 0 };
    if (g.state == LINK_HOST) {
        if (kind == ASK) {
            packet o;
            head(&o, &g.k, ROOM);
            w8(&o, (unsigned)players());
            w8(&o, (unsigned)g.open);
            wn(&o, g.about, LINK_ABOUT);
            post(&o, &g.k, from);
        } else if (kind == JOIN) join_heard(instance, from, t);
        else for (int i = 1; i < LINK_PLAYERS; i++) {
            if (!g.peers[i].used || g.peers[i].instance != instance) continue;
            if (kind == STATE) state_heard(&g.peers[i], &r, from, t);
            else if (kind == BYE) drop(i);
        }
    } else if (g.state == LINK_JOINING && kind == SLOT && r32(&r) == g.instance) {
        const unsigned slot = r8(&r);
        if (slot >= LINK_PLAYERS) { g.state = LINK_REFUSED; return; }
        g.me = (int)slot;
        g.peers[0] = (peer){ .used = 1, .instance = instance, .at = from, .joined = t, .changed = t, .heard = 0 };
        g.began = t;
        g.state = LINK_GUEST;
    } else if (g.state == LINK_GUEST && g.peers[0].instance == instance) {
        if (kind == STATE) state_heard(&g.peers[0], &r, from, t);
        else if (kind == BYE) g.state = LINK_LOST;
    }
}

static void plain(int kind, const key *k, address to) {
    packet o;
    head(&o, k, kind);
    if (kind == ASK) for (int i = 0; i < LINK_ABOUT; i++) w8(&o, 0);     /* no smaller than what comes back */
    post(&o, k, to);
}

/* Whatever is due, and when there will be more. */
static double work(double t) {
    double next = t + 1;
    const int outside = g.state == LINK_HOST || g.wants;
    if (outside && !offline() && (g_stun[0].port || g_stun[1].port)) {
        const double again = g.public[0].port && g.public[1].port ? STUN_AGAIN : t - g.began < 5 ? 0.4 : STUN_AGAIN;
        if (t >= g.stunned + again) { stun_ask(); g.stunned = t; }
        next = least(next, g.stunned + again);
    }

    if (g.state == LINK_HOST) {
        settle_code(t);
        if (!g.coded) next = least(next, g.began + CODE_WAIT + 0.01);
        if (t < g.knock_until) {
            plain(KNOCK, &g.k, g.knock);
            next = least(next, t + 0.25);
        }
        for (int i = 1; i < LINK_PLAYERS; i++) {
            peer *p = &g.peers[i];
            if (!p->used) continue;
            if (t - fmax(p->heard, p->joined) > (p->heard ? GONE : 3)) { drop(i); continue; }
            if (t >= state_due(p)) state_send(p, t);
            next = least(next, state_due(p));
        }
    } else if (g.state == LINK_LOOKING) {
        const double pace = t - g.began < 2 ? 0.3 : 1;
        if (t >= g.looked + pace) { look_around(); g.looked = t; }
        next = least(next, g.looked + pace);
        for (int i = 0; i < ROOMS; i++) {
            found *f = &g.rooms[i];
            if (!f->used) continue;
            const int wanted = g.wants && !memcmp(f->k.secret, g.wanted, SECRET);
            if (f->known && t - f->heard > 5) { f->known = 0; f->good = -1; }
            if (!f->known && !wanted && f->heard && t - f->heard > 15) { f->used = 0; continue; }
            const double every = f->known ? 1 : TRY * 2;
            if (t >= f->tried + every) {
                f->tried = t;
                for (int w = 0; w < f->ways; w++) if (f->good < 0 || f->good == w) plain(ASK, &f->k, f->way[w]);
            }
            next = least(next, f->tried + every);
        }
    } else if (g.state == LINK_JOINING) {
        const found *f = &g.rooms[g.target];
        if (t - g.began > GONE) g.state = LINK_LOST;
        else for (int w = 0; w < f->ways; w++) if (f->good < 0 || f->good == w) plain(JOIN, &g.k, f->way[w]);
        next = t + TRY;
    } else if (g.state == LINK_GUEST) {
        peer *p = &g.peers[0];
        if (t - fmax(p->heard, p->joined) > GONE) g.state = LINK_LOST;
        else {
            if (t >= state_due(p)) state_send(p, t);
            next = least(next, state_due(p));
        }
    }
    while (g_late && g_late->at <= t) {
        late *l = g_late;
        g_late = l->next;
        send_now(l->to, l->d, l->n);
        free(l);
    }
    if (g_late) next = least(next, g_late->at);
    return next;
}

static void *run(void *unused) {
    (void)unused;
    thread_urgent("link");
    pthread_mutex_lock(&g_lock);
    if (g.state == LINK_HOST && !offline()) net_map(own_port(), mapped);
    while (g.running) {
        const double t = now(), next = work(t);
        const double wait = next - now();
        const int s = g.socket;
        const bell woken = g.bell;
        pthread_mutex_unlock(&g_lock);
        const int some = net_wait(s, &woken, wait);
        pthread_mutex_lock(&g_lock);
        if (!g.running) break;
        if (some) for (int i = 0; i < 64; i++) {
            uint8_t d[1600];
            struct sockaddr_in a;
            socklen_t size = sizeof a;
            const ssize_t n = recvfrom(g.socket, (void *)d, sizeof d, 0, (struct sockaddr *)&a, &size);
            if (n <= 0) break;
            heard(d, (int)n, (address){ a.sin_addr.s_addr, a.sin_port }, now());
        }
    }
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

/* ---- what the game's side calls -------------------------------------------- */

static int begin(link_state state) {
    link_leave();
    pthread_mutex_lock(&g_lock);
    memset(&g, 0, sizeof g);
    g.me = -1;
    net_start();
    g.socket = (int)socket(AF_INET, SOCK_DGRAM, 0);
    const int on = 1;
    int bound = 0;
    if (g.socket >= 0) {
        setsockopt(g.socket, SOL_SOCKET, SO_BROADCAST, (sock_value)&on, sizeof on);
        const int voice = 0xB8;         /* ahead of downloads, where a router looks at it */
        setsockopt(g.socket, IPPROTO_IP, IP_TOS, (sock_value)&voice, sizeof voice);
        net_no_wait(g.socket);
        for (int i = 0; i <= PORTS && !bound; i++) {
            if (state != LINK_HOST) i = PORTS;
            struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(i < PORTS ? (uint16_t)(PORT + i) : 0) };
            bound = bind(g.socket, (struct sockaddr *)&a, sizeof a) == 0;
        }
    }
    if (!bound || bell_open(&g.bell) != 0) {
        if (g.socket >= 0) close_socket(g.socket);
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    random_bytes(&g.instance, sizeof g.instance);
    g.state = state;
    g.began = now();
    g.running = 1;
    if (state == LINK_HOST) {
        uint8_t secret[SECRET];
        random_bytes(secret, SECRET);
        key_make(&g.k, secret);
        g.me = 0;
        g.open = 1;
        g.there = 1;
    }
    if (pthread_create(&g_thread, NULL, run, NULL) != 0) {
        g.running = 0;
        g.state = LINK_OFF;
        close_socket(g.socket); bell_close(&g.bell);
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static void servers(void) {
    pthread_t t;
    pthread_mutex_lock(&g_lock);
    const int ask = !g_stun_asked && !offline();
    if (ask) g_stun_asked = 1;
    pthread_mutex_unlock(&g_lock);
    if (ask && pthread_create(&t, NULL, resolve, NULL) == 0) pthread_detach(t);
}

int link_host(const void *about, int size) {
    if (begin(LINK_HOST) != 0) return -1;
    pthread_mutex_lock(&g_lock);
    memcpy(g.about, about, (size_t)(size < LINK_ABOUT ? size : LINK_ABOUT));
    pthread_mutex_unlock(&g_lock);
    servers();
    return 0;
}

void link_open(int open) {
    pthread_mutex_lock(&g_lock);
    g.open = open;
    pthread_mutex_unlock(&g_lock);
}

int link_look(const char *code) {
    uint8_t d[CODE_BYTES];
    const int wants = decode(code, d, CODE_BYTES, CODE_LETTERS);
    if (link_now() != LINK_LOOKING && begin(LINK_LOOKING) != 0) return -1;
    if (!wants) return 0;
    pthread_mutex_lock(&g_lock);
    if (!g.wants || memcmp(g.wanted, d + 6, SECRET)) {
        memcpy(g.wanted, d + 6, SECRET);
        g.wants = 1;
        g.began = now();
        found *f = room_with(d + 6);
        const address a = get_address(d);
        if (f) {
            room_way(f, a);
            room_way(f, (address){ a.ip, htons(PORT) });      /* a port the host has opened by hand */
        }
    }
    pthread_mutex_unlock(&g_lock);
    servers();
    wake();
    return 0;
}

int link_rooms(link_room *out, int most) {
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < ROOMS && n < most; i++) if (g.rooms[i].used && g.rooms[i].known) out[n++] = g.rooms[i].room;
    pthread_mutex_unlock(&g_lock);
    return n;
}

void link_join(uint32_t id) {
    pthread_mutex_lock(&g_lock);
    if (g.state == LINK_LOOKING) {
        g.state = LINK_LOST;
        for (int i = 0; i < ROOMS; i++) if (g.rooms[i].used && g.rooms[i].room.id == id) {
            g.target = i;
            g.k = g.rooms[i].k;
            g.began = now();
            g.state = LINK_JOINING;
        }
    }
    pthread_mutex_unlock(&g_lock);
    wake();
}

static void say_bye(void) {
    for (int i = 0; i < LINK_PLAYERS; i++) if (g.peers[i].used) for (int k = 0; k < 3; k++) plain(BYE, &g.k, g.peers[i].at);
}
void link_bye(void) {
    pthread_mutex_lock(&g_lock);
    if (g.running) say_bye();
    pthread_mutex_unlock(&g_lock);
}

void link_leave(void) {
    pthread_mutex_lock(&g_lock);
    if (!g.running) { g.state = LINK_OFF; pthread_mutex_unlock(&g_lock); return; }
    say_bye();
    g.running = 0;
    g.state = LINK_OFF;
    g.me = -1;
    g.there = 0;
    net_unmap();
    bell_ring(&g.bell);
    pthread_mutex_unlock(&g_lock);
    pthread_join(g_thread, NULL);
    close_socket(g.socket); bell_close(&g.bell);
    while (g_late) { late *l = g_late; g_late = l->next; free(l); }
}

link_state link_now(void) {
    pthread_mutex_lock(&g_lock);
    const link_state s = g.state;
    pthread_mutex_unlock(&g_lock);
    return s;
}

int link_me(void) {
    pthread_mutex_lock(&g_lock);
    const int me = g.state == LINK_HOST || g.state == LINK_GUEST ? g.me : -1;
    pthread_mutex_unlock(&g_lock);
    return me;
}

unsigned link_there(void) {
    pthread_mutex_lock(&g_lock);
    const unsigned there = g.state == LINK_HOST || g.state == LINK_GUEST ? g.there : 0;
    pthread_mutex_unlock(&g_lock);
    return there;
}

void link_put(int record, const void *data, int size) {
    if (record < 0 || record >= LINK_RECORDS || size <= 0 || size > LINK_RECORD) return;
    pthread_mutex_lock(&g_lock);
    if ((g.state == LINK_HOST || g.state == LINK_GUEST) && owner(record) == g.me && (g.me == 0 || record >= LINK_SHARED)) {
        memcpy(g.record[record].data, data, (size_t)size);
        g.record[record].size = size;
        changed(record);
    }
    pthread_mutex_unlock(&g_lock);
}

void link_flush(void) {
    pthread_mutex_lock(&g_lock);
    int due = 0;
    for (int i = 0; i < LINK_PLAYERS; i++) due |= g.peers[i].used && !g.peers[i].again && waiting(&g.peers[i]);
    pthread_mutex_unlock(&g_lock);
    if (due) wake();
}

int link_take(int *record, void *data) {
    int size = 0;
    pthread_mutex_lock(&g_lock);
    for (int r = 0; r < LINK_RECORDS && !size; r++) {
        if (!g.record[r].fresh) continue;
        g.record[r].fresh = 0;
        *record = r;
        size = g.record[r].size;
        memcpy(data, g.record[r].data, (size_t)size);
    }
    pthread_mutex_unlock(&g_lock);
    return size;
}

double link_time(void) {
    pthread_mutex_lock(&g_lock);
    const double t = now() + (g.state == LINK_GUEST ? g.offset : 0);
    pthread_mutex_unlock(&g_lock);
    return t * 1000;
}

int link_quality(int player) {
    pthread_mutex_lock(&g_lock);
    const int q = player == g.me ? 100 : player >= 0 && player < LINK_PLAYERS && g.there >> player & 1 ? g.quality[player] : 0;
    pthread_mutex_unlock(&g_lock);
    return q;
}

int link_ping(int player) {
    pthread_mutex_lock(&g_lock);
    const int p = player >= 0 && player < LINK_PLAYERS ? g.ping[player] : 0;
    pthread_mutex_unlock(&g_lock);
    return p;
}

void link_code(char out[LINK_CODE]) {
    uint8_t d[CODE_BYTES];
    *out = 0;
    pthread_mutex_lock(&g_lock);
    if (g.state == LINK_HOST && g.coded) {
        put_address(d, g.code_at);
        memcpy(d + 6, g.k.secret, SECRET);
        encode(d, CODE_BYTES, CODE_LETTERS, out);
    }
    pthread_mutex_unlock(&g_lock);
}

void link_reply(char out[LINK_CODE]) {
    uint8_t d[REPLY_BYTES];
    *out = 0;
    pthread_mutex_lock(&g_lock);
    const address a = g.public[0].port ? g.public[0] : g.public[1];
    if (g.running && a.port) {
        put_address(d, a);
        encode(d, REPLY_BYTES, REPLY_LETTERS, out);
    }
    pthread_mutex_unlock(&g_lock);
}

int link_reach(const char *reply) {
    uint8_t d[REPLY_BYTES];
    if (!decode(reply, d, REPLY_BYTES, REPLY_LETTERS)) return 0;
    pthread_mutex_lock(&g_lock);
    g.knock = get_address(d);
    g.knock_until = now() + 90;
    pthread_mutex_unlock(&g_lock);
    wake();
    return 1;
}
