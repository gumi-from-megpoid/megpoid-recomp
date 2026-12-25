/* See net.h. */
#include "net.h"
#include "port.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#endif
#ifdef __APPLE__
#include <dns_sd.h>
#endif

void net_start(void) {
#ifdef _WIN32
    static atomic_int once;
    WSADATA d;
    if (!atomic_exchange(&once, 1)) WSAStartup(MAKEWORD(2, 2), &d);
#endif
}

void net_no_wait(int s) {
#ifdef _WIN32
    u_long yes = 1;
    ioctlsocket((SOCKET)s, FIONBIO, &yes);
    /* Or a packet to a port nobody listens at makes the next recvfrom fail. */
    DWORD no = 0, n;
    WSAIoctl((SOCKET)s, 0x9800000C /* SIO_UDP_CONNRESET */, &no, sizeof no, NULL, 0, &n, NULL, NULL);
#else
    fcntl(s, F_SETFL, O_NONBLOCK);
#endif
}

int net_own(uint32_t *ip, uint32_t *broadcast, int most) {
    int n = 0;
#ifdef _WIN32
    ULONG size = 1 << 15;
    IP_ADAPTER_ADDRESSES *all = malloc(size), *i;
    if (all && GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, all, &size) == ERROR_SUCCESS)
        for (i = all; i && n < most; i = i->Next) {
            if (i->OperStatus != IfOperStatusUp || i->IfType == IF_TYPE_SOFTWARE_LOOPBACK || i->IfType == IF_TYPE_TUNNEL || !i->FirstUnicastAddress) continue;
            const IP_ADAPTER_UNICAST_ADDRESS *a = i->FirstUnicastAddress;
            const uint32_t at = ((struct sockaddr_in *)(void *)a->Address.lpSockaddr)->sin_addr.s_addr, bits = a->OnLinkPrefixLength;
            ip[n] = at;
            broadcast[n++] = at | (bits < 32 ? htonl(0xFFFFFFFFu >> bits) : 0);
        }
    free(all);
#else
    struct ifaddrs *all, *i;
    if (getifaddrs(&all) != 0) return 0;
    for (i = all; i && n < most; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && !(i->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))) {
            ip[n] = ((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr.s_addr;
            broadcast[n++] = (i->ifa_flags & IFF_BROADCAST) && i->ifa_dstaddr ? ((struct sockaddr_in *)(void *)i->ifa_dstaddr)->sin_addr.s_addr : 0;
        }
    freeifaddrs(all);
#endif
    return n;
}

int bell_open(bell *b) {
#ifdef _WIN32
    /* Only sockets can be waited for: one that sends to itself. */
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int n = sizeof a;
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return -1;
    if (bind(s, (struct sockaddr *)&a, sizeof a) || getsockname(s, (struct sockaddr *)&a, &n) || connect(s, (struct sockaddr *)&a, sizeof a)) { closesocket(s); return -1; }
    b->s[0] = b->s[1] = (int)s;
    net_no_wait((int)s);
#else
    if (pipe(b->s) != 0) return -1;
    for (int i = 0; i < 2; i++) net_no_wait(b->s[i]);
#endif
    return 0;
}

void bell_ring(const bell *b) {
    const char c = 0;
#ifdef _WIN32
    send(b->s[1], &c, 1, 0);
#else
    (void)!write(b->s[1], &c, 1);
#endif
}

void bell_close(bell *b) {
    close_socket(b->s[0]);
    if (b->s[1] != b->s[0]) close_socket(b->s[1]);
}

int net_wait(int s, const bell *b, double seconds) {
    const int ms = (int)ceil(fmax(0, seconds) * 1000);
    char junk[64];
#ifdef _WIN32
    WSAPOLLFD f[2] = { { (SOCKET)s, POLLRDNORM, 0 }, { b ? (SOCKET)b->s[0] : INVALID_SOCKET, POLLRDNORM, 0 } };
    WSAPoll(f, b ? 2 : 1, ms);
    if (b && f[1].revents) while (recv((SOCKET)b->s[0], junk, sizeof junk, 0) > 0) { }
#else
    struct pollfd f[2] = { { s, POLLIN, 0 }, { b ? b->s[0] : -1, POLLIN, 0 } };
    poll(f, 2, ms);
    if (b && f[1].revents) while (read(b->s[0], junk, sizeof junk) == sizeof junk) { }
#endif
    return f[0].revents != 0;
}

/* ---- the router ------------------------------------------------------------------- */

typedef struct { uint16_t port; on_mapped *tell; atomic_int stop, users; } wish;
static wish *g_wish;
static pthread_mutex_t g_wish_lock = PTHREAD_MUTEX_INITIALIZER;

static void drop(wish *w) { if (atomic_fetch_sub(&w->users, 1) == 1) free(w); }

#ifdef __APPLE__

static void DNSSD_API said(DNSServiceRef r, DNSServiceFlags f, uint32_t i, DNSServiceErrorType e, uint32_t ip, DNSServiceProtocol p,
                           uint16_t inside, uint16_t outside, uint32_t ttl, void *context) {
    (void)r; (void)f; (void)i; (void)p; (void)inside; (void)ttl;
    const wish *w = context;
    if (!e && outside && !atomic_load(&w->stop)) w->tell(ip, outside);
}

static void *map_main(void *arg) {
    wish *w = arg;
    DNSServiceRef map = NULL;
    if (DNSServiceNATPortMappingCreate(&map, 0, 0, kDNSServiceProtocol_UDP, w->port, w->port, 0, said, w) == kDNSServiceErr_NoError) {
        while (!atomic_load(&w->stop)) if (net_wait(DNSServiceRefSockFD(map), NULL, 0.25) && DNSServiceProcessResult(map) != kDNSServiceErr_NoError) break;
        DNSServiceRefDeallocate(map);
    }
    drop(w);
    return NULL;
}

#else

#define LEASE 3600u             /* seconds */

/* The way out of this network; 0 if there is none. */
static uint32_t gateway(void) {
#ifdef _WIN32
    MIB_IPFORWARDROW row;
    return GetBestRoute(htonl(0x08080808), 0, &row) == NO_ERROR ? row.dwForwardNextHop : 0;
#else
    unsigned long to, by, flags;
    char line[256];
    uint32_t found = 0;
    FILE *f = fopen("/proc/net/route", "r");
    while (f && !found && fgets(line, sizeof line, f)) if (sscanf(line, "%*s %lx %lx %lx", &to, &by, &flags) == 3 && !to && flags & 2) found = (uint32_t)by;
    if (f) fclose(f);
    if (!found) {               /* Android does not say: it is nearly always the first of the network */
        uint32_t ip[1], wide[1];
        if (net_own(ip, wide, 1) && wide[0]) {
            uint32_t mask = ntohl(wide[0]) ^ ntohl(ip[0]), all = 1;
            while (all - 1 < mask) all <<= 1;
            found = htonl((ntohl(ip[0]) & ~(all - 1)) | 1);
        }
    }
    return found;
#endif
}

static int ask(int s, const struct sockaddr_in *to, const void *d, int n, uint8_t *got, int room, int kind) {
    for (int turn = 0; turn < 3; turn++) {
        sendto(s, d, (size_t)n, 0, (const struct sockaddr *)to, sizeof *to);
        while (net_wait(s, NULL, 0.25 * (1 << turn))) {
            const int k = (int)recv(s, (void *)got, (size_t)room, 0);
            if (k <= 0) break;
            if (kind < 0 || (k >= 12 && got[0] == 0 && got[1] == kind && !got[2] && !got[3])) return k;
        }
    }
    return 0;
}

/* RFC 6886. */
static int nat_pmp(uint16_t port, unsigned lease, uint32_t *ip, uint16_t *outside) {
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(5351), .sin_addr.s_addr = gateway() };
    const int s = to.sin_addr.s_addr ? (int)socket(AF_INET, SOCK_DGRAM, 0) : -1;
    if (s < 0) return 0;
    uint8_t got[64], d[12] = { 0, 1, 0, 0, 0, 0, 0, 0, (uint8_t)(lease >> 24), (uint8_t)(lease >> 16), (uint8_t)(lease >> 8), (uint8_t)lease };
    memcpy(d + 4, &port, 2);
    memcpy(d + 6, &port, 2);
    net_no_wait(s);
    int ok = 0;
    if (!lease) sendto(s, (const void *)d, 12, 0, (struct sockaddr *)&to, sizeof to);
    else if (ask(s, &to, "\0\0", 2, got, sizeof got, 128) >= 12) {
        memcpy(ip, got + 8, 4);
        if (ask(s, &to, d, 12, got, sizeof got, 129) >= 16) { memcpy(outside, got + 10, 2); ok = 1; }
    }
    close_socket(s);
    return ok;
}

/* One HTTP question. What comes back, for the caller to free; NULL if nothing does. */
static char *http(uint32_t ip, uint16_t port, const char *ask_for, uint32_t *own) {
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = port, .sin_addr.s_addr = ip }, me;
    socklen_t size = sizeof me;
    const int s = (int)socket(AF_INET, SOCK_STREAM, 0);
    char *all = NULL;
    size_t n = 0;
    if (s < 0) return NULL;
#ifdef _WIN32
    const DWORD wait = 3000;
#else
    const struct timeval wait = { .tv_sec = 3 };
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (sock_value)&wait, sizeof wait);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (sock_value)&wait, sizeof wait);
    if (connect(s, (struct sockaddr *)&to, sizeof to) == 0 && send(s, ask_for, strlen(ask_for), 0) == (int)strlen(ask_for) && (all = malloc(65537))) {
        if (own && getsockname(s, (struct sockaddr *)&me, &size) == 0) *own = me.sin_addr.s_addr;
        for (int k; n < 65536 && (k = (int)recv(s, all + n, 65536 - n, 0)) > 0; ) n += (size_t)k;
        all[n] = 0;
        if (!n) { free(all); all = NULL; }
    }
    close_socket(s);
    return all;
}

static char *between(const char *s, const char *from, const char *to) {
    const char *a = s ? strcasestr(s, from) : NULL, *b = a ? strcasestr(a + strlen(from), to) : NULL;
    return b ? str_trim(str_part(a + strlen(from), (size_t)(b - a) - strlen(from))) : NULL;
}

typedef struct { uint32_t ip, own; uint16_t port; char path[256], type[128]; } upnp_device;

/* Only a router on this network is spoken to, whatever address the answer gives. */
static int upnp_find(upnp_device *r) {
    static const char SEARCH[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
    const struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(1900), .sin_addr.s_addr = htonl(0xEFFFFFFA) };
    const uint32_t router = gateway();
    const int s = (int)socket(AF_INET, SOCK_DGRAM, 0);
    int ok = 0;
    if (s < 0) return 0;
    net_no_wait(s);
    for (int turn = 0; turn < 2 && !ok; turn++) {
        sendto(s, SEARCH, sizeof SEARCH - 1, 0, (const struct sockaddr *)&to, sizeof to);
        while (!ok && net_wait(s, NULL, 1.5)) {
            char d[2048];
            struct sockaddr_in from;
            socklen_t size = sizeof from;
            const int n = (int)recvfrom(s, d, sizeof d - 1, 0, (struct sockaddr *)&from, &size);
            if (n <= 0) break;
            d[n] = 0;
            unsigned a, b, c, e, port = 80;
            int used = 0;
            const char *at = between(d, "location:", "\r\n");
            if (!at || (router && from.sin_addr.s_addr != router) || strncasecmp(at, "http://", 7) || sscanf(at + 7, "%u.%u.%u.%u%n:%u%n", &a, &b, &c, &e, &used, &port, &used) < 4) continue;
            r->ip = htonl(a << 24 | b << 16 | c << 8 | e);
            r->port = htons((uint16_t)port);
            if (r->ip != from.sin_addr.s_addr) continue;
            char *page = http(r->ip, r->port, str("GET %s HTTP/1.0\r\nHost: %u.%u.%u.%u:%u\r\n\r\n", at[7 + used] ? at + 7 + used : "/", a, b, c, e, port), &r->own);
            static const char *const TYPE[] = { "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANPPPConnection:1" };
            for (int i = 0; page && i < 3 && !ok; i++) {
                const char *service = strstr(page, TYPE[i]), *path = service ? between(service, "<controlURL>", "</controlURL>") : NULL;
                if (!path) continue;
                if (!strncasecmp(path, "http://", 7)) path = path + 7 + strcspn(path + 7, "/");
                snprintf(r->path, sizeof r->path, "%s%s", *path == '/' ? "" : "/", path);
                snprintf(r->type, sizeof r->type, "%s", TYPE[i]);
                ok = 1;
            }
            free(page);
        }
    }
    close_socket(s);
    return ok;
}

static char *upnp_ask(const upnp_device *r, const char *action, const char *with) {
    const char *body = str("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
                           "<s:Body><u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>", action, r->type, with, action);
    const uint32_t ip = ntohl(r->ip);
    char *a = http(r->ip, r->port, str("POST %s HTTP/1.0\r\nHost: %u.%u.%u.%u:%u\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\n\r\n%s",
                                         r->path, ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, ntohs(r->port), r->type, action, (int)strlen(body), body), NULL);
    char *in = a && strstr(a, " 200 ") ? str("%s", a) : NULL;
    free(a);
    return in;
}

static int upnp(upnp_device *r, uint16_t port, unsigned lease, uint32_t *ip) {
    const unsigned p = ntohs(port);
    if (!lease) { if (r->ip) upnp_ask(r, "DeletePortMapping", str("<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol>", p)); return 0; }
    if (!r->ip && !upnp_find(r)) { r->ip = 0; return 0; }
    const uint32_t me = ntohl(r->own);
    for (int turn = 0; turn < 2; turn++) {
        /* Some take only leases without an end. */
        if (!upnp_ask(r, "AddPortMapping", str("<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%u</NewInternalPort>"
                "<NewInternalClient>%u.%u.%u.%u</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>game</NewPortMappingDescription><NewLeaseDuration>%u</NewLeaseDuration>",
                p, p, me >> 24, me >> 16 & 255, me >> 8 & 255, me & 255, turn ? 0 : lease))) continue;
        const char *at = between(upnp_ask(r, "GetExternalIPAddress", ""), "<NewExternalIPAddress>", "</NewExternalIPAddress>");
        unsigned a, b, c, d;
        if (!at || sscanf(at, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return 0;
        *ip = htonl(a << 24 | b << 16 | c << 8 | d);
        return 1;
    }
    return 0;
}

static void *map_main(void *arg) {
    wish *w = arg;
    upnp_device r = { 0 };
    int way = 0;
    for (unsigned at = 0; !atomic_load(&w->stop); at++) {
        if (at % (LEASE / 2 * 4) == 0) {
            void *pool = pool_in();
            uint32_t ip = 0;
            uint16_t outside = w->port;
            way = nat_pmp(w->port, LEASE, &ip, &outside) ? 1 : !atomic_load(&w->stop) && upnp(&r, w->port, LEASE, &ip) ? 2 : way;
            if (ip && !atomic_load(&w->stop)) w->tell(ip, outside);
            pool_out(pool);
            if (!way) break;
        }
        sleep_seconds(0.25);
    }
    void *pool = pool_in();
    uint32_t ip;
    uint16_t outside;
    if (way == 1) nat_pmp(w->port, 0, &ip, &outside);
    if (way == 2) upnp(&r, w->port, 0, &ip);
    pool_out(pool);
    drop(w);
    return NULL;
}

#endif

void net_map(uint16_t port, on_mapped *tell) {
    net_unmap();
    wish *w = calloc(1, sizeof *w);
    pthread_t t;
    if (!w) return;
    w->port = port;
    w->tell = tell;
    atomic_store(&w->users, 2);
    if (pthread_create(&t, NULL, map_main, w) != 0) { free(w); return; }
    pthread_detach(t);
    pthread_mutex_lock(&g_wish_lock);
    g_wish = w;
    pthread_mutex_unlock(&g_wish_lock);
}

void net_unmap(void) {
    pthread_mutex_lock(&g_wish_lock);
    wish *w = g_wish;
    g_wish = NULL;
    pthread_mutex_unlock(&g_wish_lock);
    if (w) { atomic_store(&w->stop, 1); drop(w); }
}
