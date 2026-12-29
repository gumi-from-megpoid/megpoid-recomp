/* PlayStation 3 networking (PSL1GHT BSD sockets) for full crossplay with desktop/mobile clients.
 * Multi-byte fields in link/versus/session wire payloads are normalized to little-endian via ps3_le16/ps3_le32. */
#include "ps3.h"
#include <net/net.h>
#include <net/netctl.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <string.h>

static int g_net_ready;

int ps3_net_init(void) {
    if (netInitialize() != 0) return -1;
    if (netCtlInit() != 0) return -1;
    g_net_ready = 1;
    return 0;
}

void ps3_net_shutdown(void) {
    if (g_net_ready) {
        netCtlTerm();
        netDeinitialize();
        g_net_ready = 0;
    }
}
