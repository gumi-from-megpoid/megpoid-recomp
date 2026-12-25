/* Sockets, where systems differ about them; and the router. IPv4 only, addresses as they are in a packet. */
#ifndef MEGPOID_NET_H
#define MEGPOID_NET_H

#include <stdint.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#define close_socket closesocket
typedef const char *sock_value;
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define close_socket close
typedef const void *sock_value;
#endif

void net_start(void);                   /* before anything else here; any number of times */
void net_no_wait(int s);
/* This computer's own addresses, that of its loopback not among them, and the broadcast address of each. */
int  net_own(uint32_t *ip, uint32_t *broadcast, int most);

/* A bell another thread can ring: waiting for a socket ends with it. */
typedef struct { int s[2]; } bell;
int  bell_open(bell *b);
void bell_ring(const bell *b);
void bell_close(bell *b);
/* 1 if there is something on the socket. */
int  net_wait(int s, const bell *b, double seconds);

/* Asks the router to let UDP packets to `port` in, by NAT-PMP or UPnP, and tells where from outside: on another
 * thread, once or not at all. Kept up until net_unmap, which waits for no answer. Ports as in a packet. */
typedef void on_mapped(uint32_t ip, uint16_t port);
void net_map(uint16_t port, on_mapped *tell);
void net_unmap(void);

#endif
