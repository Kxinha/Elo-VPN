/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* t_wg.c: the WireGuard code and the port filter by themselves.
 *   cc -g -fsanitize=address,undefined -o /tmp/t_wg tests/t_wg.c src/wg.c src/filter.c vendor/monocypher.c && /tmp/t_wg
 * "t_wg hash" prints BLAKE2s of many lengths, to compare with another implementation. */
#include "../src/filter.h"
#include "../src/wg.h"
#include "../vendor/monocypher.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t seed = 1;
static uint32_t r32(void) { return seed = seed * 1664525u + 1013904223u, seed ^ seed >> 15; }
void rnd(void *p, size_t n) { for (uint8_t *b = p; n--;) *b++ = (uint8_t)(r32() >> 8); }
static int64_t clock_ms = 1000000;
int64_t mono(void) { return clock_ms; }
int64_t wall(void) { return 1790000000000 + clock_ms; }
void wg_sooner(int64_t t) { (void)t; }

/* two PCs in one program: the code keeps its state in static variables, so
 * the other PC is a second copy of it */
static uint8_t sent[64][2048];
static int sent_n[64], nsent;
void wg_emit(const struct ep *to, const uint8_t *b, int n)
{
    (void)to;
    if (nsent < 64) memcpy(sent[nsent], b, (size_t)n), sent_n[nsent++] = n;
}
#define wg_peers b_peers
#define wg_top b_top
#define wg_init b_init
#define wg_wipe b_wipe
#define wg_find b_find
#define wg_add b_add
#define wg_del b_del
#define wg_alive b_alive
#define wg_rest b_rest
#define wg_timers b_timers
#define wg_send_start b_send_start
#define wg_seal b_seal
#define wg_send_done b_send_done
#define wg_recv_start b_recv_start
#define wg_open b_open
#define wg_recv_done b_recv_done
#define wg_handshake b_handshake
#define blake2s b_blake2s
void b_del(struct wg_peer *p);
int b_send_start(struct wg_peer *p, struct wg_job *j, int64_t now);
void b_seal(const struct wg_job *j, uint8_t *m, int n);
void b_send_done(struct wg_peer *p, int n, int data, int64_t now);
#include "../src/wg.c"
#undef wg_peers
#undef wg_top
#undef wg_init
#undef wg_wipe
#undef wg_find
#undef wg_add
#undef wg_del
#undef wg_alive
#undef wg_rest
#undef wg_timers
#undef wg_send_start
#undef wg_seal
#undef wg_send_done
#undef wg_recv_start
#undef wg_open
#undef wg_recv_done
#undef wg_handshake
#undef blake2s
extern struct wg_peer *wg_peers[WG_PEERS];
extern int wg_top;
void wg_init(const uint8_t k[32]);
void wg_wipe(void);
struct wg_peer *wg_add(const uint8_t k[32]);
void wg_del(struct wg_peer *p);
void wg_alive(struct wg_peer *p, int s, int64_t now);
int64_t wg_timers(int64_t now);
int wg_send_start(struct wg_peer *p, struct wg_job *j, int64_t now);
void wg_seal(const struct wg_job *j, uint8_t *m, int n);
void wg_send_done(struct wg_peer *p, int n, int data, int64_t now);
int wg_recv_start(const uint8_t *m, int n, struct wg_job *j, int64_t now);
int wg_open(const struct wg_job *j, uint8_t *m, int n);
struct wg_peer *wg_recv_done(const struct wg_job *j, int n, int data, const struct ep *from, int64_t now);
void wg_handshake(uint8_t *m, int n, const struct ep *from, int64_t now);
void blake2s(uint8_t *out, int len, const void *k, int klen, const void *in, size_t n);

static int bad, good;
static void check(const char *what, int ok) { if (ok) good++; else bad++, printf("FAIL %s\n", what); }
static const struct ep A = {.a = {5, 5, 5, 5}, .port = 1000}, B = {.a = {6, 6, 6, 6}, .port = 2000};

/* everything waiting goes to the other side; 1 = one data packet was accepted there */
static int to_b(void)
{
    int k = nsent, ok = 0;
    static uint8_t m[64][2048];
    int l[64];
    for (int i = 0; i < k; i++) memcpy(m[i], sent[i], (size_t)sent_n[i]), l[i] = sent_n[i];
    nsent = 0;
    for (int i = 0; i < k; i++) {
        struct wg_job j;
        if (m[i][0] != 4) { b_handshake(m[i], l[i], &A, clock_ms); continue; }
        if (!b_recv_start(m[i], l[i], &j, clock_ms)) continue;
        int n = b_open(&j, m[i], l[i]);
        if (n >= 0 && b_recv_done(&j, l[i], n > 0, &A, clock_ms)) ok++;
    }
    return ok;
}
static int to_a(void)
{
    int k = nsent, ok = 0;
    static uint8_t m[64][2048];
    int l[64];
    for (int i = 0; i < k; i++) memcpy(m[i], sent[i], (size_t)sent_n[i]), l[i] = sent_n[i];
    nsent = 0;
    for (int i = 0; i < k; i++) {
        struct wg_job j;
        if (m[i][0] != 4) { wg_handshake(m[i], l[i], &B, clock_ms); continue; }
        if (!wg_recv_start(m[i], l[i], &j, clock_ms)) continue;
        int n = wg_open(&j, m[i], l[i]);
        if (n >= 0 && wg_recv_done(&j, l[i], n > 0, &B, clock_ms)) ok++;
    }
    return ok;
}
static int data_a(struct wg_peer *p, int n)
{
    struct wg_job j;
    uint8_t m[2048];
    if (!wg_send_start(p, &j, clock_ms)) return 0;
    memset(m + WG_HEAD, 7, (size_t)n);
    wg_seal(&j, m, n), wg_emit(&B, m, n + 32), wg_send_done(p, n + 32, 1, clock_ms);
    return 1;
}
static void wireguard(void)
{
    uint8_t ka[32], kb[32], pa[32], pb[32];
    rnd(ka, 32), rnd(kb, 32);
    crypto_x25519_public_key(pa, ka), crypto_x25519_public_key(pb, kb);
    wg_init(ka), b_init(kb);
    struct wg_peer *b = wg_add(pb), *a = b_add(pa);
    b->ep = B, a->ep = A;
    check("no key yet", !data_a(b, 16));
    check("one hello", nsent == 1 && sent_n[0] == 148);
    uint8_t first[148];
    memcpy(first, sent[0], 148);
    to_b(), check("one answer", nsent == 1 && sent_n[0] == 92);
    to_a(), check("shows that the keys work", nsent == 1 && sent_n[0] == 32);
    check("that is accepted", to_b() == 1 && a->cur.ok && b->cur.ok);
    check("data goes", data_a(b, 160) && to_b() == 1);
    /* the same first message again: silence */
    nsent = 0, clock_ms += 1000, b_handshake(first, 148, &A, clock_ms), check("an old hello is not answered", nsent == 0);
    /* a copy of a data packet counts once, also when it comes late */
    data_a(b, 160);
    uint8_t copy[200];
    int cn = sent_n[0];
    memcpy(copy, sent[0], (size_t)cn);
    check("first time", to_b() == 1);
    memcpy(sent[0], copy, (size_t)cn), sent_n[0] = cn, nsent = 1, check("second time", to_b() == 0);
    for (int i = 0; i < 1990; i++) nsent = 0, data_a(b, 16);
    data_a(b, 16), to_b();
    memcpy(sent[0], copy, (size_t)cn), sent_n[0] = cn, nsent = 1, check("much later", to_b() == 0);
    nsent = 0, data_a(b, 16), memcpy(copy, sent[0], 48);
    for (int i = 0; i < 2000; i++) nsent = 0, data_a(b, 16);
    to_b(), memcpy(sent[0], copy, 48), sent_n[0] = 48, nsent = 1, check("late by 2000 packets is still good", to_b() == 1);
    nsent = 0, data_a(b, 16), memcpy(copy, sent[0], 48);
    for (int i = 0; i < 2100; i++) nsent = 0, data_a(b, 16);
    to_b(), memcpy(sent[0], copy, 48), sent_n[0] = 48, nsent = 1, check("late by 2100 is not", to_b() == 0);
    /* one bit wrong anywhere */
    int any = 0;
    for (int i = 0; i < 48 * 8; i++) {
        nsent = 0, data_a(b, 16), sent[0][i / 8] ^= (uint8_t)(1 << (i & 7));
        any += to_b();
    }
    check("one bit changed is refused", any == 0);
    /* a day of packets in both directions, the clock running: always a key */
    int lost = 0, both = 0;
    for (int i = 0; i < 86400 * 2; i++) {
        clock_ms += 500;
        nsent = 0, wg_timers(clock_ms), to_b(), to_a(), to_b();
        nsent = 0, b_timers(clock_ms), to_a(), to_b(), to_a();
        nsent = 0;
        if (!data_a(b, 32)) lost++;
        both += to_b(), to_a(), to_b();
        struct wg_job j;
        uint8_t m[200];
        nsent = 0;
        if (b_send_start(a, &j, clock_ms)) memset(m, 0, 200), b_seal(&j, m, 32), wg_emit(&A, m, 64), b_send_done(a, 64, 1, clock_ms), both += to_a();
        else lost++;
        to_b(), to_a();
    }
    check("a day of traffic", lost == 0 && both == 86400 * 4);
    if (lost || both != 86400 * 4) printf("lost %d, arrived %d\n", lost, both);
    /* too many handshakes: a cookie is asked for, and an honest PC gets through with it */
    nsent = 0;
    clock_ms += 10000;
    for (int i = 0; i < 150; i++) {
        uint8_t x[148] = {1};
        rnd(x + 4, 112);
        uint8_t k[32], t[40] = "mac1----";
        memcpy(t + 8, pb, 32), blake2s(k, 32, 0, 0, t, 40), blake2s(x + 116, 16, k, 32, x, 116);
        b_handshake(x, 148, &A, clock_ms);
    }
    check("busy: cookies", nsent > 0 && sent[0][0] == 3 && sent_n[0] == 64);
    nsent = 0, b->said = -1000000, b->t_retry = 0, memset(&b->cur, 0, sizeof b->cur), data_a(b, 16);
    check("hello while busy", nsent == 1 && sent[0][0] == 1);
    to_b(), check("gets a cookie", nsent == 1 && sent[0][0] == 3), to_a();
    nsent = 0, clock_ms += 900, b->said = -1000000, data_a(b, 16);
    for (int i = 0; i < 101; i++) { uint8_t x[148] = {1}; b_handshake(x, 148, &A, clock_ms); }
    to_b(), check("with the cookie it is answered", nsent == 1 && sent[0][0] == 2);
    int answers = 0;
    for (int i = 0; i < 45; i++) {
        clock_ms += 21, nsent = 0, b->said = -1000000, b->t_retry = 0, memset(&b->cur, 0, sizeof b->cur), data_a(b, 16);
        for (int k = 0; k < 9; k++) { uint8_t x[148] = {1}; b_handshake(x, 148, &B, clock_ms); }
        to_b(), answers += nsent == 1 && sent[0][0] == 2;
    }
    check("and no more than 20 in a second", answers >= 15 && answers <= 40);
    if (answers < 15 || answers > 40) printf("  %d answers\n", answers);
    /* one quiet second later nobody is asked any more, also when a hello comes now and then */
    for (int i = 0; i < 3; i++) { uint8_t x[148] = {1}; clock_ms += 1100, b_handshake(x, 148, &A, clock_ms); }
    clock_ms += 1100, nsent = 0, b->said = b->cookie_at = -1000000, b->t_retry = 0, memset(&b->cur, 0, sizeof b->cur), data_a(b, 16);
    to_b(), check("quiet again: no cookie", nsent == 1 && sent[0][0] == 2);
    /* garbage of any length */
    for (int i = 0; i < 400000; i++) {
        uint8_t m[256];
        int n = (int)(r32() % 200);
        static const int real[] = {148, 92, 64, 32, 48};
        if (r32() & 1) n = real[r32() % 5];
        rnd(m, sizeof m), m[0] = (uint8_t)(1 + r32() % 4), m[1] = m[2] = m[3] = 0;
        if (r32() & 1) m[4] = m[8] = 0;
        struct wg_job j;
        if (m[0] == 4) { if (wg_recv_start(m, n, &j, clock_ms) && wg_open(&j, m, n) >= 0) check("garbage opened", 0); }
        else wg_handshake(m, n, &B, clock_ms);
        nsent = 0;
    }
    check("garbage", 1);
    /* as many as there is room for: each one keeps its own numbers */
    wg_wipe(), wg_init(ka);
    int added = 0;
    for (int i = 0; i < WG_PEERS + 5; i++) { uint8_t k[32], o[32]; rnd(k, 32), crypto_x25519_public_key(o, k), added += !!wg_add(o); }
    check("512 friends", added == WG_PEERS && wg_top == WG_PEERS);
    for (int i = 10; i < WG_PEERS; i++) wg_del(wg_peers[i]);
    check("and fewer again", wg_top == 10);
    wg_wipe(), b_wipe();
    check("none left", wg_top == 0);
}

/* The second key: both know each other, and only connect when it is the same on both sides. */
static void second_key(void)
{
    static const uint8_t none[32];
    uint8_t ka[32], kb[32], pa[32], pb[32], one[32], two[32];
    rnd(ka, 32), rnd(kb, 32), rnd(one, 32), rnd(two, 32);
    crypto_x25519_public_key(pa, ka), crypto_x25519_public_key(pb, kb);
    const uint8_t *with[4][2] = {{one, one}, {one, two}, {one, none}, {none, two}};
    for (int i = 0; i < 4; i++) for (int who = 0; who < 2; who++) { /* also with the other side beginning */
        wg_init(ka), b_init(kb), nsent = 0, clock_ms += 10000;
        struct wg_peer *b = wg_add(pb), *a = b_add(pa);
        b->ep = B, a->ep = A, memcpy(b->psk, with[i][0], 32), memcpy(a->psk, with[i][1], 32);
        int got = 0;
        if (who) wg_alive(b, 25, clock_ms), got += to_b(), got += to_a(), got += to_b();
        else b_alive(a, 25, clock_ms), got += to_a(), got += to_b(), got += to_a();
        for (int k = 0; k < 40; k++) {
            clock_ms += 500, wg_timers(clock_ms), got += to_b(), got += to_a(), got += to_b();
            b_timers(clock_ms), got += to_a(), got += to_b(), got += to_a();
        }
        check(i ? "another second key: no connection" : "the same second key", i ? !got && !a->cur.ok && !b->cur.ok && !a->wall && !b->wall : got > 0 && a->cur.ok && b->cur.ok);
        wg_wipe(), b_wipe();
    }
}

/* Two friends with nothing to say, then one of them speaks: how long until
 * it is heard? The clock jumps, so that hours take a moment. */
static void silence(void)
{
    uint8_t ka[32], kb[32], pa[32], pb[32];
    rnd(ka, 32), rnd(kb, 32);
    crypto_x25519_public_key(pa, ka), crypto_x25519_public_key(pb, kb);
    wg_init(ka), b_init(kb);
    struct wg_peer *b = wg_add(pb), *a = b_add(pa);
    b->ep = B, a->ep = A, nsent = 0;
    wg_alive(b, 25, clock_ms), to_b(), to_a(), to_b(), b_alive(a, 25, clock_ms), to_a();
    int64_t worst = 0;
    int slow = 0;
    for (int k = 0; k < 3000; k++) {
        int64_t end = clock_ms + 1000 + r32() % 400000;
        while (clock_ms < end) {
            /* both timers in the same moment, the messages cross on the way */
            nsent = 0;
            int64_t t = wg_timers(clock_ms);
            int an = nsent;
            static uint8_t m[64][2048];
            int l[64];
            for (int i = 0; i < an; i++) memcpy(m[i], sent[i], 2048), l[i] = sent_n[i];
            nsent = 0;
            int64_t u = b_timers(clock_ms);
            to_a(); /* what b said, before what a said gets there */
            int bn = nsent;
            static uint8_t m2[64][2048];
            int l2[64];
            for (int i = 0; i < bn; i++) memcpy(m2[i], sent[i], 2048), l2[i] = sent_n[i];
            for (int i = 0; i < an; i++) memcpy(sent[i], m[i], 2048), sent_n[i] = l[i];
            nsent = an, to_b(), to_a(), to_b(), to_a();
            for (int i = 0; i < bn; i++) memcpy(sent[i], m2[i], 2048), sent_n[i] = l2[i];
            nsent = bn, to_b(), to_a(), to_b(), to_a();
            if (u < t) t = u;
            clock_ms = t > clock_ms ? t : clock_ms + 1;
            if (clock_ms > end) clock_ms = end;
        }
        int64_t from = clock_ms;
        for (int i = 0; i < 200; i++) {
            nsent = 0;
            data_a(b, 48);
            if (to_b()) break;
            to_a(), to_b(), clock_ms += 100, nsent = 0, wg_timers(clock_ms), to_b(), to_a(), to_b(), nsent = 0, b_timers(clock_ms), to_a(), to_b(), to_a();
        }
        if (clock_ms - from > worst) worst = clock_ms - from;
        if (clock_ms - from > 150) slow++;
    }
    check("heard at once after any silence", slow == 0);
    if (slow) printf("  %d of 3000 times late, the worst %lld ms\n", slow, (long long)worst);
    wg_wipe(), b_wipe();
}

/* ---- the filter */
static uint8_t q[1600];
static int packet(int proto, uint32_t src, uint32_t dst, int sp, int dp, int flags)
{
    memset(q, 0, 64);
    q[0] = 0x45, q[3] = 60, q[8] = 64, q[9] = (uint8_t)proto;
    for (int i = 0; i < 4; i++) q[12 + i] = (uint8_t)(src >> (24 - 8 * i)), q[16 + i] = (uint8_t)(dst >> (24 - 8 * i));
    q[20] = (uint8_t)(sp >> 8), q[21] = (uint8_t)sp, q[22] = (uint8_t)(dp >> 8), q[23] = (uint8_t)dp;
    if (proto == 6) q[33] = (uint8_t)flags;
    if (proto == 1) q[20] = (uint8_t)flags, q[24] = (uint8_t)(sp >> 8), q[25] = (uint8_t)sp;
    return 60;
}
static void filter(void)
{
    const uint32_t me = 0x0a420101, he = 0x0a420202, all = 0x0a42ffff;
    int64_t t = 1000000;
    struct rule r[2] = {{R_TCP, 80, 90}, {R_UDP, 7777, 7777}};
    filter_rules(0, 1, r, 2);
    check("closed port", !filter_in(q, packet(6, he, me, 5000, 22, 2), 0, t));
    check("open port", filter_in(q, packet(6, he, me, 5000, 85, 2), 0, t));
    check("only its protocol", !filter_in(q, packet(17, he, me, 5000, 85, 0), 0, t) && filter_in(q, packet(17, he, me, 5000, 7777, 0), 0, t));
    check("answer nobody asked for", !filter_in(q, packet(6, he, me, 443, 40000, 0x12), 0, t));
    filter_out(q, packet(6, me, he, 40000, 443, 2), 0, t);
    check("answer", filter_in(q, packet(6, he, me, 443, 40000, 0x12), 0, t));
    check("a new connection is not an answer", !filter_in(q, packet(6, he, me, 443, 40000, 2), 0, t));
    check("answer of somebody else", !filter_in(q, packet(6, he + 1, me, 443, 40000, 0x12), 0, t));
    check("ping", filter_in(q, packet(1, he, me, 1, 0, 8), 0, t) && !filter_in(q, packet(1, he, me, 1, 0, 0), 0, t));
    filter_out(q, packet(1, me, he, 9, 0, 8), 0, t), check("pong", filter_in(q, packet(1, he, me, 9, 0, 0), 0, t));
    check("redirect", !filter_in(q, packet(1, he, me, 9, 0, 5), 0, t));
    check("game on the network", filter_in(q, packet(17, he, all, 5000, 27015, 0), 1, t) && !filter_in(q, packet(17, he, all, 5000, 137, 0), 1, t));
    filter_out(q, packet(17, me, all, 6000, 27015, 0), 1, t);
    check("who was asked may answer", filter_in(q, packet(17, he, me, 27015, 6000, 0), 0, t) && !filter_in(q, packet(17, he, me, 27015, 6001, 0), 0, t));
    check("but not much later", !filter_in(q, packet(17, he, me, 27016, 6000, 0), 0, t + 20000));
    packet(17, he, me, 1, 2, 0), q[6] = 0, q[7] = 100, check("a piece without the first", !filter_in(q, 60, 0, t));
    packet(17, he, me, 1, 7777, 0), q[6] = 0x20, q[4] = 9, check("first piece", filter_in(q, 60, 0, t));
    packet(17, he, me, 1, 2, 0), q[7] = 100, q[4] = 9, check("the rest of it", filter_in(q, 60, 0, t));
    /* the same for IPv6 */
    uint8_t s6[100] = {0x60, [5] = 20, 6, 64}, d6[100];
    addr6((uint8_t[4]){1, 2, 3, 4}, s6 + 8), addr6((uint8_t[4]){9, 9, 9, 9}, s6 + 24);
#define SIX(proto_, a_, b_, flags_) (memcpy(d6, s6, 100), d6[6] = (proto_), d6[40] = (a_) >> 8, d6[41] = (uint8_t)(a_), d6[42] = (b_) >> 8, d6[43] = (uint8_t)(b_), d6[53] = (flags_), d6)
#define ICMP_(type_) (memcpy(d6, s6, 100), d6[6] = 58, d6[40] = (type_), d6[45] = 7, d6)
    check("IPv6 closed port", !filter_in(SIX(6, 5000, 22, 2), 60, 0, t)), check("IPv6 open port", filter_in(SIX(6, 5000, 85, 2), 60, 0, t));
    check("IPv6 ping", filter_in(ICMP_(128), 60, 0, t) && !filter_in(ICMP_(129), 60, 0, t));
    memcpy(d6, s6, 100), addr6((uint8_t[4]){9, 9, 9, 9}, d6 + 8), addr6((uint8_t[4]){1, 2, 3, 4}, d6 + 24), d6[6] = 58, d6[40] = 128, d6[45] = 7;
    filter_out(d6, 60, 0, t), check("IPv6 pong", filter_in(ICMP_(129), 60, 0, t));
    memcpy(d6, s6, 100), addr6((uint8_t[4]){9, 9, 9, 9}, d6 + 8), addr6((uint8_t[4]){1, 2, 3, 4}, d6 + 24), d6[6] = 6, d6[40] = 200, d6[43] = 80, d6[53] = 2;
    filter_out(d6, 60, 0, t), check("IPv6 answer", filter_in(SIX(6, 80, 51200, 0x12), 60, 0, t) && !filter_in(SIX(6, 80, 51201, 0x12), 60, 0, t) && !filter_in(SIX(6, 80, 51200, 2), 60, 0, t));
    int nd = 0;
    for (int i = 0; i < 2; i++) for (int k = 133; k <= 137; k++) filter_rules(i, 1, r, 2), nd += filter_in(ICMP_(k), 60, i, t);
    check("no routers or neighbours, not even when open", !nd), filter_rules(0, 1, r, 2);
    memcpy(d6, s6, 100), d6[6] = 60, d6[40] = 6, d6[41] = 0, d6[48] = 0, d6[49] = 9, d6[51] = 22, d6[61] = 2, d6[5] = 28;
    check("behind another header, closed", !filter_in(d6, 68, 0, t)), d6[51] = 85, check("and open", filter_in(d6, 68, 0, t));
    filter_rules(0, 0, r, 2), check("games off", !filter_in(q, packet(17, he, all, 5000, 27015, 0), 1, t));
    filter_rules(1, 0, r, 2), check("open to all", filter_in(q, packet(6, he, me, 5000, 22, 2), 0, t));
    filter_rules(0, 1, r, 2), filter_forget();
    /* one friend with many connections does not take the places of the others */
    int64_t hour = t + 3600000;
    filter_out(q, packet(6, me, he, 40000, 443, 2), 0, t), filter_in(q, packet(6, he, me, 443, 40000, 0x12), 0, t), filter_out(q, packet(6, me, he, 40000, 443, 0x10), 0, t);
    for (int i = 0; i < 60000; i++) filter_in(q, packet(6, he + 1, me, 1024 + i, 85, 2), 0, hour), filter_out(q, packet(6, me, he + 1, 85, 1024 + i, 0x12), 0, hour);
    check("the quiet connection of another friend stays", filter_in(q, packet(6, he, me, 443, 40000, 0x10), 0, hour));
    filter_in(q, packet(6, he, me, 443, 40000, 0x11), 0, hour), check("the last words of a connection", filter_in(q, packet(6, he, me, 443, 40000, 0x10), 0, hour + 60000));
    check("then it is forgotten", !filter_in(q, packet(6, he, me, 443, 40000, 0x10), 0, hour + 200000));
    filter_out(q, packet(17, me, he, 41000, 5000, 0), 0, t);
    int alive = 1;
    for (int i = 1; i < 10; i++) alive &= filter_in(q, packet(17, he, me, 5000, 41000, 0), 0, t + i * 100000);
    check("UDP that only comes in goes on", alive), check("until it stops", !filter_in(q, packet(17, he, me, 5000, 41000, 0), 0, t + 1100000));
    /* pieces of two friends at the same time, and of one that sends far too many */
#define PIECE(from_, port_, n_, rest_) (packet(17, from_, me, 1, port_, 0), q[4] = (uint8_t)((n_) >> 8), q[5] = (uint8_t)(n_), q[6] = (rest_) ? 0 : 0x20, q[7] = (rest_) ? 100 : 0, filter_in(q, 60, 0, t))
    int got = 0;
    for (int i = 0; i < 500; i++) {
        for (uint32_t k = 0; k < 2; k++) got += PIECE(he + k, 7777, i, 0);
        for (uint32_t k = 0; k < 2; k++) got += PIECE(he + k, 2, i, 1);
    }
    check("pieces of two friends", got == 2000), got = 0;
    for (int i = 0; i < 50; i++) {
        PIECE(he, 7777, i, 0);
        for (int k = 0; k < 100; k++) packet(1, he + 1, me, k, 0, 8), q[5] = (uint8_t)k, q[6] = 0x20, filter_in(q, 60, 0, t);
        got += PIECE(he, 2, i, 1);
    }
    check("nobody cuts the pieces of another", got == 50);
    /* an error only from the friend that the packet went to */
    uint8_t inner[28];
    filter_out(q, packet(17, me, he, 42000, 6000, 0), 0, t), memcpy(inner, q, 28);
    packet(1, he, me, 0, 0, 3), memcpy(q + 28, inner, 28), check("error of a friend", filter_in(q, 60, 0, t));
    packet(1, he + 1, me, 0, 0, 3), memcpy(q + 28, inner, 28), check("not of another one", !filter_in(q, 60, 0, t));
    check("a service is not a game", !filter_in(q, packet(17, he, all, 5000, 3389, 0), 1, t) && !filter_in(q, packet(17, he, all, 5000, 161, 0), 1, t));
    /* IPv6 in pieces: the header has to be right behind */
    memcpy(d6, s6, 100), d6[5] = 24, d6[6] = 44, d6[40] = 17, d6[43] = 1, d6[47] = 5, d6[50] = 7777 >> 8, d6[51] = 7777 & 255;
    check("IPv6 first piece", filter_in(d6, 64, 0, t));
    memcpy(d6, s6, 100), d6[5] = 32, d6[6] = 44, d6[40] = 60, d6[43] = 1, d6[47] = 6, d6[48] = 17, d6[58] = 7777 >> 8, d6[59] = 7777 & 255;
    check("IPv6 piece with more headers", !filter_in(d6, 72, 0, t));
    for (int i = 0; i < 3000000; i++) {
        int n = (int)(r32() % 90);
        uint8_t *m = malloc((size_t)n + 1); /* its own piece of memory, so that one byte too far is noticed */
        rnd(m, (size_t)n);
        if (n > 9 && r32() % 8) m[0] = (uint8_t)(0x45 + r32() % 3), m[2] = 0, m[3] = (uint8_t)n, m[9] = (uint8_t[]){1, 6, 17, 47}[r32() & 3];
        if (n > 7 && r32() % 4) m[6] = m[7] = 0;
        if (n > 40 && r32() % 3 == 0) m[0] = 0x60, m[4] = 0, m[5] = (uint8_t)(n - 40), m[6] = (uint8_t[]){58, 6, 17, 44, 0, 60, 43}[r32() % 7];
        filter_noise(m, n), filter_in(m, n, (int)(r32() & 1), t), filter_out(m, n, (int)(r32() & 1), t);
        free(m);
    }
    check("garbage", 1);
    filter_forget();
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "hash")) {
        uint8_t in[300], o[32];
        for (int i = 0; i < 300; i++) in[i] = (uint8_t)(i * 7);
        for (int n = 0; n < 300; n++) for (int k = 0; k <= 32; k += 16) for (int l = 16; l <= 32; l += 16) {
            blake2s(o, l, in + 1, k, in, (size_t)n);
            printf("%d %d %d ", n, k, l);
            for (int i = 0; i < l; i++) printf("%02x", o[i]);
            puts("");
        }
        return 0;
    }
    wireguard(), second_key(), silence(), filter();
    printf("passed %d, failed %d\n", good, bad);
    return bad > 0;
}
