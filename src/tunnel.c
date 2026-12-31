/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tunnel.c: carries the traffic between friends on systems whose kernel has
 * no WireGuard and no VXLAN. What goes over the Internet is the same as with
 * Linux, so both kinds of PC are in the same networks.
 *
 *   a program -> network card -> [Ethernet + VXLAN + UDP + IP] -> WireGuard -> UDP
 *
 * One thread takes the packets of this PC, another one those of the friends.
 * The first also looks after the times of WireGuard. Both sleep when there is
 * nothing to carry. elod.c, in the main thread, gives orders through the same
 * functions that nl.c has for the Linux kernel. */
#include "os.h"
#include "elo.h"
#include "filter.h"
#include "thread.h"
#include "tunnel.h"
#include "wg.h"
#include "../vendor/monocypher.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32 /* these sockets are not in the list of the main loop */
#undef close
#define close(s) closesocket((SOCKET)(s))
#endif

#define NET4 (10u << 24 | 66u << 16)
#define ALL4 (NET4 | 0xffff)
#define VNI 0xE10
#define OUTER (20 + 8 + 8 + 14) /* IP, UDP, VXLAN, Ethernet */
#define PACKET 2048
#define MAX_ALT 48
#define MAX_QUEUE 256    /* from anybody */
#define MAX_FRIENDS 4096 /* from friends: in a large network all of them talk at once */

struct virt { uint32_t ip, under; uint8_t mac[6], ip6[16]; };
struct msg { struct msg *next; struct ep from; uint32_t under; int n; uint8_t b[]; };
struct queue { struct msg *first, *last; int n; };

static mutex big = MUTEX, small = MUTEX; /* the peers; the rest. Who has both took big first */
static struct virt virt[WG_PEERS];
static struct queue raws, ctls;
static int sock4 = -1, sock6 = -1, ike = -1, alts[MAX_ALT], dying[MAX_ALT], ndying, news = -1, rung, prod = -1, running, stop;
static thread out_thread, in_thread;
static uint32_t my_ip, my_under;
static uint8_t my_mac[6], my_ip6[16];
static int have6; /* the card has that one */
static int64_t next_timer;

static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static void put_be32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24), b[1] = (uint8_t)(v >> 16), b[2] = (uint8_t)(v >> 8), b[3] = (uint8_t)v; }
static void put_be16(uint8_t *b, unsigned v) { b[0] = (uint8_t)(v >> 8), b[1] = (uint8_t)v; }

/* A socket that hears only itself: writing to it wakes up who waits for it. */
static int bell(void)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t n = sizeof a;
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s >= 0 && (bind(s, (void *)&a, sizeof a) || getsockname(s, (void *)&a, &n) || connect(s, (void *)&a, n))) close(s), s = -1;
    return s;
}
static int ring(int s) { return s >= 0 && send(s, "", 1, MSG_DONTWAIT | MSG_NOSIGNAL) == 1; }
static void hush(int s) { char c[8]; while (recv(s, c, sizeof c, MSG_DONTWAIT) > 0) {} }

static void put_msg(struct queue *q, const struct ep *from, uint32_t under, const uint8_t *b, int n)
{
    struct msg *m = malloc(sizeof *m + (size_t)n);
    if (!m) return;
    m->next = 0, m->under = under, m->n = n;
    if (from) m->from = *from;
    memcpy(m->b, b, (size_t)n);
    mutex_lock(&small);
    if (q->n >= (q == &ctls ? MAX_FRIENDS : MAX_QUEUE)) free(m);
    else {
        if (!q->first) q->first = m;
        else q->last->next = m;
        q->last = m, q->n++;
    }
    if (!rung) rung = ring(news);
    mutex_unlock(&small);
}
void tun_again(void)
{
    mutex_lock(&small);
    if (!rung) rung = ring(news);
    mutex_unlock(&small);
}
/* -1 when there is none */
static int get_msg(struct queue *q, uint8_t *b, int cap, struct ep *from, uint32_t *under)
{
    mutex_lock(&small);
    struct msg *m = q->first;
    if (m) q->first = m->next, q->n--;
    mutex_unlock(&small);
    if (!m) return -1;
    int n = m->n < cap ? m->n : cap;
    memcpy(b, m->b, (size_t)n);
    if (from) *from = m->from;
    if (under) *under = m->under;
    free(m);
    return n;
}
int tun_news(void) { return news < 0 ? news = bell() : news; }
/* Before both queues are read, to the end or until tun_again(): in this order,
 * whatever comes while they are read is either seen now or rings again. */
void tun_heard(void)
{
    hush(news);
    mutex_lock(&small);
    rung = 0;
    mutex_unlock(&small);
}
int tun_raw(uint8_t *b, int cap, struct ep *from) { return get_msg(&raws, b, cap, from, 0); }
int tun_ctl(uint8_t *b, int cap, uint32_t *under) { return get_msg(&ctls, b, cap, 0, under); }

/* --------------------------------------------------------- to the Internet */
int tun_send(const struct ep *to, const void *b, int n)
{
    struct sockaddr_storage d;
    socklen_t dn = ep_sa(to, &d);
    int alt = to->via >= VIA_ALT, s;
    if (alt) mutex_lock(&small); /* it can be closed at any time */
    s = alt ? alts[to->via - VIA_ALT] : to->via == VIA_IKE ? ike : to->v6 ? sock6 : sock4;
    int bad = s < 0 || sendto(s, b, (size_t)n, MSG_DONTWAIT, (void *)&d, dn) < 0;
    if (alt) mutex_unlock(&small);
    return bad ? -1 : 0;
}
void wg_emit(const struct ep *to, const uint8_t *b, int n) { tun_send(to, b, n); }
void wg_sooner(int64_t t)
{
    if (t >= next_timer) return;
    __atomic_store_n(&next_timer, t, __ATOMIC_RELAXED);
    card_wake();
}
/* n bytes at m + WG_HEAD for the friend in this place; there is room after them */
static void encrypt_to(int slot, uint8_t *m, int n)
{
    struct wg_job j;
    struct ep to;
    int pad = -n & 15, go = 0;
    int64_t now = mono();
    memset(m + WG_HEAD + n, 0, (size_t)pad), n += pad;
    mutex_lock(&big);
    struct wg_peer *p = wg_peers[slot];
    if (p && p->allowed && (go = wg_send_start(p, &j, now))) to = p->ep, wg_send_done(p, n + WG_HEAD + WG_TAG, 1, now);
    mutex_unlock(&big);
    if (!go) return;
    wg_seal(&j, m, n);
    memset(&j, 0, sizeof j);
    tun_send(&to, m, n + WG_HEAD + WG_TAG);
}
/* the IP and UDP headers of what goes inside the tunnel */
static void outer(uint8_t *b, uint32_t to, unsigned port, int n)
{
    uint32_t s = 0;
    memset(b, 0, 28);
    b[0] = 0x45, put_be16(b + 2, (unsigned)n + 28), b[6] = 0x40, b[8] = 64, b[9] = 17;
    put_be32(b + 12, my_under), put_be32(b + 16, to);
    for (int i = 0; i < 20; i += 2) s += (uint32_t)b[i] << 8 | b[i + 1];
    s = (s & 0xffff) + (s >> 16), s += s >> 16;
    put_be16(b + 10, ~s & 0xffff);
    put_be16(b + 20, port), put_be16(b + 22, port), put_be16(b + 24, (unsigned)n + 8);
}
void tun_ctl_send(uint32_t under, const void *b, int n)
{
    uint8_t m[WG_HEAD + PACKET];
    if (n > PACKET - 100) return;
    for (int i = 0; i < wg_top; i++) if (virt[i].under == under) { /* the main thread, the only one that changes this list */
        outer(m + WG_HEAD, under, CTL_PORT, n), memcpy(m + WG_HEAD + 28, b, (size_t)n);
        encrypt_to(i, m, n + 28);
        return;
    }
}

/* ------------------------------------------------- packets of this PC */
static void from_card(const uint8_t *ip, int n)
{
    uint8_t m[WG_HEAD + PACKET], *b = m + WG_HEAD, eth[14] = {255, 255, 255, 255, 255, 255, [12] = 8}; /* IPv4 inside */
    int v6 = n >= 40 && ip[0] >> 4 == 6, all;
    uint32_t to = 0;
    if (n < 20 || n > PACKET - 100) return;
    if (v6) {
        if (!__atomic_load_n(&have6, __ATOMIC_ACQUIRE) || memcmp(ip + 8, my_ip6, 16)) return;
        all = ip[24] == 0xff;
    } else {
        if (ip[0] >> 4 != 4 || be32(ip + 12) != my_ip) return;
        to = be32(ip + 16), all = to == ALL4 || to == 0xffffffff || to >> 28 == 14;
    }
    if (all && filter_noise(ip, n)) return;
    mutex_lock(&small);
    filter_out(ip, n, all, mono());
    mutex_unlock(&small);
    memcpy(eth + 6, my_mac, 6);
    if (v6) eth[12] = 0x86, eth[13] = 0xdd;
    if (v6 && all) memcpy(eth, (uint8_t[6]){0x33, 0x33, ip[36], ip[37], ip[38], ip[39]}, 6);
    if (to >> 28 == 14) memcpy(eth, (uint8_t[6]){1, 0, 0x5e, ip[17] & 0x7f, ip[18], ip[19]}, 6);
    for (int i = 0, end = 1; i < end; i++) {
        struct virt v = {0};
        mutex_lock(&big);
        end = wg_top;
        while (!all && i < end && (v6 ? memcmp(virt[i].ip6, ip + 24, 16) : virt[i].ip != to)) i++;
        struct wg_peer *p = i < end ? wg_peers[i] : 0;
        if (p && p->allowed && (!all || p->cur.ok)) v = virt[i];
        mutex_unlock(&big);
        if (!v.ip) {
            if (all) continue;
            return;
        }
        if (!all) memcpy(eth, v.mac, 6);
        outer(b, v.under, VX_PORT, 8 + 14 + n);
        memcpy(b + 28, (uint8_t[8]){8, 0, 0, 0, 0, VNI >> 8, VNI & 255, 0}, 8);
        memcpy(b + 36, eth, 14), memcpy(b + OUTER, ip, (size_t)n);
        encrypt_to(i, m, OUTER + n);
        if (!all) return;
    }
}
void tun_shout(const uint8_t *ip, int n) { from_card(ip, n); }
THREAD(out_loop)
{
    (void)arg;
    while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        int n;
        uint8_t *b = card_take(&n);
        if (b) from_card(b, n), card_done(b);
        int64_t now = mono(), t = __atomic_load_n(&next_timer, __ATOMIC_RELAXED);
        if (now >= t) {
            mutex_lock(&big);
            __atomic_store_n(&next_timer, INT64_MAX, __ATOMIC_RELAXED);
            t = wg_timers(now);
            if (t < next_timer) __atomic_store_n(&next_timer, t, __ATOMIC_RELAXED);
            t = next_timer;
            mutex_unlock(&big);
        }
        if (!b) card_wait(t - now);
    }
    return 0;
}

/* ------------------------------------------------- packets of friends */
static void to_card(const struct virt *v, const uint8_t *x, int n)
{
    if (n < 8 + 14 + 20 || x[0] != 8 || (x[4] << 16 | x[5] << 8 | x[6]) != VNI) return;
    const uint8_t *e = x + 8, *ip = e + 14;
    int all = e[0] & 1, len;
    if (!all && memcmp(e, my_mac, 6)) return;
    n -= 8 + 14;
    /* each friend only as himself, and only to this PC */
    if (e[12] == 8 && !e[13]) {
        uint32_t to = be32(ip + 16);
        len = ip[2] << 8 | ip[3];
        if (ip[0] >> 4 != 4 || len < 20 || len > n || be32(ip + 12) != v->ip) return;
        if (all ? !(to == ALL4 || to == 0xffffffff || to >> 28 == 14) : to != my_ip) return;
    } else {
        if (e[12] != 0x86 || e[13] != 0xdd || n < 40 || !__atomic_load_n(&have6, __ATOMIC_ACQUIRE)) return;
        len = 40 + (ip[4] << 8 | ip[5]);
        if (ip[0] >> 4 != 6 || len > n || memcmp(ip + 8, v->ip6, 16)) return;
        if (all ? ip[24] != 0xff : memcmp(ip + 24, my_ip6, 16)) return;
    }
    mutex_lock(&small);
    int ok = filter_in(ip, len, all, mono());
    mutex_unlock(&small);
    if (ok) card_give(ip, len);
}
static void from_friend(const struct virt *v, const uint8_t *b, int n)
{
    int len = n < 28 ? 0 : b[2] << 8 | b[3], in = n < 28 ? 0 : b[24] << 8 | b[25], port = n < 28 ? 0 : b[22] << 8 | b[23];
    if (len < 28 || len > n || b[0] != 0x45 || b[9] != 17 || b[6] & 0x3f || b[7] || in < 8 || in + 20 > len) return;
    if (be32(b + 12) != v->under || be32(b + 16) != my_under) return;
    if (port == VX_PORT) to_card(v, b + 28, in - 8);
    else if (port == CTL_PORT && (b[20] << 8 | b[21]) == CTL_PORT && in > 8 && in - 8 <= PACKET) /* as in on_ctl() */ put_msg(&ctls, 0, v->under, b + 28, in - 8);
}
static void from_net(uint8_t *b, int n, const struct ep *from)
{
    struct wg_job j;
    if (n < 4) return;
    if (b[0] < 1 || b[0] > 4 || b[1] || b[2] || b[3]) { /* a probe, or the answer of a STUN server */
        if (n <= 1400) put_msg(&raws, from, 0, b, n);
        return;
    }
    int64_t now = mono();
    mutex_lock(&big);
    if (b[0] != 4) {
        wg_handshake(b, n, from, now);
        mutex_unlock(&big);
        return;
    }
    int go = wg_recv_start(b, n, &j, now);
    mutex_unlock(&big);
    int len = go ? wg_open(&j, b, n) : -1;
    if (len >= 0) {
        struct virt v = {0};
        mutex_lock(&big);
        struct wg_peer *p = wg_recv_done(&j, n, len > 0, from, now);
        if (p && p->allowed == virt[p->slot].under) v = virt[p->slot];
        mutex_unlock(&big);
        if (v.ip && len) from_friend(&v, b + WG_HEAD, len);
    }
    memset(&j, 0, sizeof j);
}
THREAD(in_loop)
{
    static uint8_t b[65536] __attribute__((aligned(16)));
    struct pollfd f[4 + MAX_ALT];
    uint8_t via[4 + MAX_ALT];
    (void)arg;
    while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        int n = 0;
#define WAIT_FOR(s, v) do { if ((s) >= 0) f[n].fd = (s), f[n].events = POLLIN, f[n].revents = 0, via[n++] = (uint8_t)(v); } while (0)
        WAIT_FOR(prod, 0);
        WAIT_FOR(sock4, 0);
        WAIT_FOR(sock6, 0);
        WAIT_FOR(ike, VIA_IKE);
        mutex_lock(&small);
        while (ndying) close(dying[--ndying]); /* only here nobody is listening to them */
        for (int i = 0; i < MAX_ALT; i++) WAIT_FOR(alts[i], VIA_ALT + i);
        mutex_unlock(&small);
        if (poll(f, (unsigned)n, -1) < 0) {
            usleep(20000);
            continue;
        }
        if (f[0].revents) hush(prod);
        for (int i = 1; i < n; i++) if (f[i].revents) for (int k = 0; k < 64; k++) {
            struct sockaddr_storage s;
            struct ep from;
            socklen_t sl = sizeof s;
            ssize_t r = recvfrom((int)f[i].fd, b, sizeof b, MSG_DONTWAIT, (void *)&s, &sl);
            if (r < 0) break;
            if (r == 0 || ep_from_sa(&from, &s)) continue;
            from.via = via[i];
            from_net(b, (int)r, &from);
        }
    }
    return 0;
}

/* ------------------------------------------------- orders of elod.c */
static int udp_socket(int v6, uint16_t port)
{
    struct ep any = {.v6 = (uint8_t)v6, .port = port};
    struct sockaddr_storage a;
    socklen_t n = ep_sa(&any, &a);
    int one = 1, size = 2 << 20, s = socket(v6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0) return -errno;
    if (v6) setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one);
#ifdef SO_EXCLUSIVEADDRUSE
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, &one, sizeof one);
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &size, sizeof size), setsockopt(s, SOL_SOCKET, SO_SNDBUF, &size, sizeof size);
    if (!bind(s, (void *)&a, n)) return s;
    int e = errno;
    close(s);
    return -e;
}
static void shut(int *s) { if (*s >= 0) close(*s), *s = -1; }

int nl_open(void)
{
    if (prod < 0 && (prod = bell()) < 0) return -errno;
    return tun_news() < 0 ? -errno : 0;
}
int nl_ifindex(const char *name) { return strcmp(name, IF_WG) ? 2 : 1; }
int nl_link_wg(const char *name) { return (void)name, 0; }
int nl_wg_device(int i, const uint8_t key[32], uint16_t port)
{
    uint8_t pub[32], id[4];
    uint32_t a, b;
    (void)i;
    shut(&sock4), shut(&sock6), shut(&ike);
    if ((sock4 = udp_socket(0, port)) < 0) return sock4;
    sock6 = udp_socket(1, port);
    if (sock6 == -EADDRINUSE) return shut(&sock4), -EADDRINUSE;
    ike = udp_socket(1, 500); /* for routers that only let IKE through; the system may be using it */
    for (int k = 0; k < MAX_ALT; k++) alts[k] = -1;
    wg_init(key);
    crypto_x25519_public_key(pub, key), derive(pub, id, &a, &b, my_mac);
    return 0;
}
int nl_link_vxlan(const char *name, uint32_t local, const uint8_t mac[6], int under)
{
    (void)name, (void)under, (void)mac;
    my_under = local, my_ip = NET4 | (local & 0xffff);
    return card_open(my_ip, NET_MTU);
}
int nl_addr4(int i, uint32_t ip, int plen, uint32_t brd) { return (void)i, (void)ip, (void)plen, (void)brd, 0; }
int nl_addr6(int i, const uint8_t ip[16], int plen)
{
    (void)i, (void)plen;
    memcpy(my_ip6, ip, 16);
    int r = card_addr6(ip);
    __atomic_store_n(&have6, !r, __ATOMIC_RELEASE);
    return r;
}
int nl_neigh6(int i, const uint8_t ip[16], const uint8_t mac[6], int add) { return (void)i, (void)ip, (void)mac, (void)add, 0; }
int nl_link_up(const char *name, int mtu)
{
    if (!strcmp(name, IF_WG)) return 0;
    int r = card_up(my_ip, (uint32_t)mtu);
    if (r < 0) return r;
    __atomic_store_n(&stop, 0, __ATOMIC_RELEASE), __atomic_store_n(&next_timer, 0, __ATOMIC_RELAXED);
    if (thread_start(&in_thread, in_loop)) return -EAGAIN;
    if (thread_start(&out_thread, out_loop)) return __atomic_store_n(&stop, 1, __ATOMIC_RELEASE), ring(prod), thread_join(in_thread), -EAGAIN;
    running = 1;
    return 0;
}
int nl_link_del(const char *name)
{
    if (!strcmp(name, IF_NET)) {
        if (running) {
            __atomic_store_n(&stop, 1, __ATOMIC_RELEASE), card_wake(), ring(prod);
            thread_join(in_thread), thread_join(out_thread);
            running = 0;
        }
        card_close(), filter_forget(), have6 = 0;
        return 0;
    }
    shut(&sock4), shut(&sock6), shut(&ike), tun_alts(0);
    while (ndying) close(dying[--ndying]);
    wg_wipe(), memset(virt, 0, sizeof virt);
    uint8_t b[1];
    while (tun_raw(b, 1, 0) >= 0 || tun_ctl(b, 1, 0) >= 0) {}
    return 0;
}
int nl_neigh(int i, uint32_t ip, const uint8_t mac[6], int add) { return (void)i, (void)ip, (void)mac, (void)add, 0; }
int nl_fdb(int i, const uint8_t mac[6], uint32_t dst, int add) { return (void)i, (void)mac, (void)dst, (void)add, 0; }

int nl_wg_peer(int i, const uint8_t pub[32], const struct ep *e, uint32_t allowed, int keepalive)
{
    int64_t now = mono();
    uint8_t id[4];
    (void)i;
    mutex_lock(&big);
    struct wg_peer *p = wg_find(pub);
    if (!p && (p = wg_add(pub))) derive(pub, id, &virt[p->slot].ip, &virt[p->slot].under, virt[p->slot].mac), addr6(id, virt[p->slot].ip6);
    if (p) {
        if (e) p->ep = *e;
        if (allowed == NL_NO_ADDR) p->allowed = 0, wg_rest(p);
        else if (allowed) p->allowed = allowed;
        if (keepalive >= 0) wg_alive(p, keepalive, now);
    }
    mutex_unlock(&big);
    return p ? 0 : -ENOMEM;
}
int nl_wg_peer_new(int i, const uint8_t pub[32], const uint8_t psk[32])
{
    int r = nl_wg_peer(i, pub, 0, 0, 0);
    mutex_lock(&big);
    struct wg_peer *p = wg_find(pub);
    if (p) memcpy(p->psk, psk, 32);
    mutex_unlock(&big);
    return r;
}
int nl_wg_peer_del(int i, const uint8_t pub[32])
{
    (void)i;
    mutex_lock(&big);
    struct wg_peer *p = wg_find(pub);
    if (p) memset(&virt[p->slot], 0, sizeof *virt), wg_del(p);
    mutex_unlock(&big);
    return 0;
}
int nl_wg_dump(int i, wg_cb cb)
{
    (void)i;
    for (int k = 0; k < wg_top; k++) {
        uint8_t pub[32];
        struct ep e;
        int64_t wall = 0;
        uint64_t rx = 0, tx = 0;
        mutex_lock(&big);
        struct wg_peer *p = wg_peers[k];
        if (p) memcpy(pub, p->pub, 32), e = p->ep, wall = p->wall, rx = p->rx, tx = p->tx;
        mutex_unlock(&big);
        if (p) cb(pub, &e, wall, rx, tx);
    }
    return 0;
}
void tun_rules(int open, int lan, const struct rule *r, int n)
{
    mutex_lock(&small);
    filter_rules(open, lan, r, n);
    mutex_unlock(&small);
    card_games(lan);
}
void tun_door(uint32_t from, uint16_t port, int64_t until)
{
    mutex_lock(&small);
    filter_door(from, port, until);
    mutex_unlock(&small);
}
/* A router that changes ports let one of the many sockets of elod.c through:
 * it stays open, and this friend is talked to through it. */
int tun_alt(int fd, struct ep *to)
{
    int at = -1;
    mutex_lock(&small);
    for (int i = 0; i < MAX_ALT && at < 0; i++) if (alts[i] < 0) alts[at = i] = fd;
    mutex_unlock(&small);
    if (at < 0) return -1;
    to->via = (uint8_t)(VIA_ALT + at);
    ring(prod);
    return at;
}
void tun_alts(uint64_t in_use)
{
    mutex_lock(&small);
    for (int i = 0; i < MAX_ALT; i++) if (alts[i] >= 0 && !(in_use >> i & 1) && ndying < MAX_ALT) dying[ndying++] = alts[i], alts[i] = -1;
    mutex_unlock(&small);
    ring(prod);
}

/* ---------------------------------------- a TUN device of Linux, for the tests */
#ifndef _WIN32
#include <fcntl.h>
#include <linux/if_tun.h>
#include <net/if.h>
#include <stdio.h>
#include <sys/ioctl.h>
static int card = -1, card_bell = -1;
static uint8_t room[65536];
int card_open(uint32_t ip, uint32_t mtu)
{
    struct ifreq r = {.ifr_flags = IFF_TUN | IFF_NO_PI, .ifr_name = IF_NET};
    (void)ip, (void)mtu;
    if ((card = open("/dev/net/tun", O_RDWR | O_CLOEXEC | O_NONBLOCK)) < 0 || ioctl(card, TUNSETIFF, &r) < 0) return -errno;
    return card_bell < 0 && (card_bell = bell()) < 0 ? -errno : 0;
}
int card_up(uint32_t ip, uint32_t mtu)
{
    char c[200];
    snprintf(c, sizeof c, "ip addr add 10.66.%u.%u/16 brd + dev " IF_NET " && ip link set " IF_NET " mtu %u up", ip >> 8 & 255, ip & 255, mtu);
    return system(c) ? -EIO : 0;
}
int card_addr6(const uint8_t ip[16])
{
    char c[100], a[INET6_ADDRSTRLEN];
    snprintf(c, sizeof c, "ip -6 addr add %s/64 dev " IF_NET " nodad", inet_ntop(AF_INET6, ip, a, sizeof a));
    return system(c) ? -EIO : 0;
}
void card_close(void) { shut(&card); }
void card_games(int on) { (void)on; }
uint8_t *card_take(int *n)
{
    ssize_t r = read(card, room, sizeof room);
    return r <= 0 ? 0 : (*n = (int)r, room);
}
void card_done(uint8_t *b) { (void)b; }
void card_give(const uint8_t *b, int n) { if (write(card, b, (size_t)n) < 0) {} }
void card_wait(int64_t ms)
{
    struct pollfd f[2] = {{card, POLLIN, 0}, {card_bell, POLLIN, 0}};
    poll(f, 2, ms < 0 ? 0 : ms > 3600000 ? 3600000 : (int)ms + 1);
    if (f[1].revents) hush(card_bell);
}
void card_wake(void) { ring(card_bell); }
#endif
