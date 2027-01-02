/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* elo.h: what the parts of the Elo service share. */
#ifndef ELO_H
#define ELO_H
#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#ifndef ELO_VERSION /* the tests build another one */
#define ELO_VERSION "0.29.0"
#endif
#define VOICE_MAX 200 /* one 20 ms Opus packet */
#define PHOTO_SIDE 96
#define PHOTO_BYTES (3 * PHOTO_SIDE * PHOTO_SIDE) /* RGB, rows from top to bottom */
#define IF_NET "elo0"    /* the virtual network, what games and programs see */
#define IF_WG "elowg0"   /* the encrypted tunnel under it */
#define VX_PORT 47711    /* VXLAN, only ever seen inside the tunnel */
#define CTL_PORT 47710   /* service to service messages, inside the tunnel */
#define WG_MTU 1360
#define NET_MTU 1310

/* an address and a UDP or TCP port; IPv4 uses the first 4 bytes of a.
 * via: the socket it is reached from, only with tunnel.c (0 = the usual one) */
struct ep { uint8_t v6, a[16], via; uint16_t port; };

/* a port that friends may reach */
enum { R_TCP = 1, R_UDP, R_BOTH };
#define MAX_RULES 32
struct rule { uint8_t proto; uint16_t lo, hi; };

/* ---- the system: elod.c for Linux, win/port.c for Windows ---- */
int64_t mono(void);               /* milliseconds since the PC started, asleep or not */
int64_t micro(void);              /* microseconds, to measure how long something takes */
int64_t wall(void);               /* milliseconds since 1970 */
void rnd(void *p, size_t n);

int ep_eq(const struct ep *x, const struct ep *y);
int ep_same_ip(const struct ep *x, const struct ep *y);
socklen_t ep_sa(const struct ep *e, struct sockaddr_storage *ss);
int ep_from_sa(struct ep *e, const void *sa);
int ep_parse(struct ep *e, const char *ip, int port);
const char *ep_ip(const struct ep *e);  /* static buffer */
int ep_public(const struct ep *e);      /* reachable address of the Internet */

/* ---- nl.c: rtnetlink and WireGuard generic netlink ---- */
int nl_open(void);
int nl_ifindex(const char *name);
int nl_link_del(const char *name);
int nl_link_wg(const char *name);
int nl_link_vxlan(const char *name, uint32_t local, const uint8_t mac[6], int under);
int nl_link_up(const char *name, int mtu);
int nl_addr4(int ifindex, uint32_t ip, int plen, uint32_t brd);
int nl_addr6(int ifindex, const uint8_t ip[16], int plen);
int nl_neigh6(int ifindex, const uint8_t ip[16], const uint8_t mac[6], int add);
int nl_neigh(int ifindex, uint32_t ip, const uint8_t mac[6], int add);
int nl_fdb(int ifindex, const uint8_t mac[6], uint32_t dst, int add);
int nl_wg_device(int ifindex, const uint8_t key[32], uint16_t port);
#define NL_NO_ADDR 0xffffffffu
/* e and allowed (0) may be left out, NL_NO_ADDR takes the address away; keepalive < 0 = leave */
int nl_wg_peer(int ifindex, const uint8_t pub[32], const struct ep *e, uint32_t allowed, int keepalive);
int nl_wg_peer_new(int ifindex, const uint8_t pub[32], const uint8_t psk[32]); /* psk: the second key, that both sides need too */
int nl_wg_peer_del(int ifindex, const uint8_t pub[32]);
typedef void (*wg_cb)(const uint8_t pub[32], const struct ep *e, int64_t handshake, uint64_t rx, uint64_t tx);
int nl_wg_dump(int ifindex, wg_cb cb);

/* ---- through the router (nl.c for Linux, win/net.c for Windows) ----
 * Two PCs behind the same router do not always see each other: the guests of a
 * Wi-Fi are kept apart, and so are a virtual machine on macvtap and its host.
 * The router still reaches both. A packet handed to it for the other PC goes
 * out again to that one. Only IPv4: that is what every home has. */
struct gate { uint32_t gw, local, mask, card; };  /* the router, this PC, its network and network card */
int gate_find(const struct ep *local, struct gate *g); /* 0 = there is one; else g is empty */
int gate_set(const struct gate *g, uint32_t ip, uint16_t port, int on); /* what Elo sends from this port to this PC goes to the router, or no longer */
void gate_clear(void);                            /* all of them, also what a crash left */
#define GATE_MARK 0xE10                           /* Linux: for the raw socket, whose packets have no port to look at */

/* ---- code.c: addresses, cards and the codes friends exchange ---- */
void derive(const uint8_t key[32], uint8_t id[4], uint32_t *ip, uint32_t *under, uint8_t mac[6]);
void addr6(const uint8_t id[4], uint8_t a[16]);
enum { K_LAN = 1, K_V6, K_V4, K_MAPPED, K_V6IKE, K_SEEN };
#define CODE_CAND 6
#define NAME_MAX_LEN 32
#define F_HARD 1      /* the NAT picks another port for every destination */
#define F_NOUDP 2     /* UDP does not get out */
struct card {
    uint8_t pub[32], flags, n;
    int16_t delta;         /* how far apart a hard NAT puts two ports */
    uint16_t port, tcp;
    uint32_t stamp;        /* seconds since 1970, the newest card wins */
    struct { uint8_t kind; struct ep e; } c[CODE_CAND];
    char name[NAME_MAX_LEN + 1];
    uint8_t signed_, sig[64]; /* by the PC that it is of: without that nobody passes it on */
};
#define CARD_MAX 256
#define CARD_SIGNED (64 + CARD_MAX)
#define BLOB_MAX 9400 /* signed list of 255 members and up to three contacts */
#define CODE_MAX (16 + (BLOB_MAX + 4) * 8 / 5)
int card_pack(const struct card *c, uint8_t out[CARD_MAX]);
int card_unpack(struct card *c, const uint8_t *b, int n);
void card_sign(struct card *c, const uint8_t key[32]);        /* with the key of this PC */
int card_signed(const struct card *c, uint8_t out[CARD_SIGNED]); /* the signature, and the card */
int card_proved(struct card *c, const uint8_t *b, int n);       /* -1 when the PC that it is of did not sign it */
void code_write(const uint8_t *b, int n, char out[CODE_MAX]);
int code_read(uint8_t out[BLOB_MAX], const char *text);
void name_clean(char *s);
void text_clean(char *s, size_t max, int message); /* a message may have lines and joined emoji */
void file_clean(char *s, size_t max);              /* only a name, never a path */

/* ---- helper.c: runs in a short lived child process ---- */
void helper_run(int out, uint16_t port, const char *stun, const char *job);
int owner_main(int argc, char **argv);             /* elod owner, see owner.c. Not on Windows */

#endif
