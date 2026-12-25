/* A friend who cannot get in tells the host a short code: the host then knocks at the friend's own address,
 * so that the host's router lets the friend's packets through. The friend is a plain socket here. */
#include "../src/host/link.c"

#include <assert.h>

int main(void) {
    setenv("MEGPOID_NET_OFFLINE", "1", 1);
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t n = sizeof at;
    assert(bind(s, (struct sockaddr *)&at, sizeof at) == 0 && getsockname(s, (struct sockaddr *)&at, &n) == 0);
    const struct timeval patience = { 3, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);

    assert(link_host("room", 4) == 0);
    pthread_mutex_lock(&g_lock);        /* what a STUN server would have told the friend */
    const address had = g.public[0];
    g.public[0] = (address){ at.sin_addr.s_addr, at.sin_port };
    pthread_mutex_unlock(&g_lock);
    char reply[LINK_CODE];
    link_reply(reply);
    pthread_mutex_lock(&g_lock);
    g.public[0] = had;
    pthread_mutex_unlock(&g_lock);
    assert(strlen(reply) == 11 && reply[5] == '-');

    uint8_t d[2048];
    assert(link_reach(reply));
    int knocks = 0;
    while (knocks < 3 && recv(s, d, sizeof d, 0) > 0) knocks++;
    link_leave();
    assert(knocks == 3);
    printf("knock: passed\n");
    return 0;
}
