/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* wg.c: the WireGuard protocol (https://www.wireguard.com/protocol/), for
 * systems whose kernel does not bring it, like Windows. It speaks with the
 * WireGuard of the Linux kernel, whose rules on time and keys it follows.
 *
 * Only the protocol is here. Packets come and go through tunnel.c, which
 * also holds the lock around everything but wg_seal() and wg_open().
 *
 * The cryptography is that of Monocypher. BLAKE2s, which it does not have,
 * is written here as in RFC 7693. */
#include "wg.h"
#include "../vendor/monocypher.h"
#include <stdlib.h>
#include <string.h>

/* the times of the protocol, in milliseconds */
#define REKEY_AFTER 120000
#define REJECT_AFTER 180000
#define RETRY_AFTER 5000
#define ANSWER_AFTER 10000
#define COOKIE_FOR 115000
#define MAX_TRIES 18
#define MAX_MESSAGES (UINT64_MAX - WG_WINDOW)
#define REKEY_MESSAGES ((uint64_t)1 << 60)
#define BUSY 100 /* handshakes in one second: more than that and strangers have to show their address is real */

enum { M_FIRST = 1, M_SECOND, M_COOKIE, M_DATA };
enum { HS_NONE, HS_SENT, HS_GOT };

struct wg_peer *wg_peers[WG_PEERS];
int wg_top;
static uint8_t key[32], pub[32], start_ck[32], start_h[32], my_mac_key[32], my_cookie_key[32], secret[32];
static int64_t secret_at, second_at, busy_until, stamp_last;
static int second_n;

/* ------------------------------------------------------------- BLAKE2s */
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v), put32(p + 4, (uint32_t)(v >> 32)); }

static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
struct b2s { uint32_t h[8]; uint64_t t; uint8_t b[64]; int n, len; };

static void b2s_block(struct b2s *s, int last)
{
    static const uint8_t sigma[10][16] = {
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
        {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
        {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
        {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
        {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};
    uint32_t v[16], m[16];
    for (int i = 0; i < 8; i++) v[i] = s->h[i], v[i + 8] = iv[i];
    for (int i = 0; i < 16; i++) m[i] = get32(s->b + 4 * i);
    v[12] ^= (uint32_t)s->t, v[13] ^= (uint32_t)(s->t >> 32);
    if (last) v[14] = ~v[14];
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
#define G(a, b, c, d, x, y) \
    a += b + (x), d = ROR(d ^ a, 16), c += d, b = ROR(b ^ c, 12), a += b + (y), d = ROR(d ^ a, 8), c += d, b = ROR(b ^ c, 7)
    for (int r = 0; r < 10; r++) {
        const uint8_t *o = sigma[r];
        G(v[0], v[4], v[8], v[12], m[o[0]], m[o[1]]), G(v[1], v[5], v[9], v[13], m[o[2]], m[o[3]]);
        G(v[2], v[6], v[10], v[14], m[o[4]], m[o[5]]), G(v[3], v[7], v[11], v[15], m[o[6]], m[o[7]]);
        G(v[0], v[5], v[10], v[15], m[o[8]], m[o[9]]), G(v[1], v[6], v[11], v[12], m[o[10]], m[o[11]]);
        G(v[2], v[7], v[8], v[13], m[o[12]], m[o[13]]), G(v[3], v[4], v[9], v[14], m[o[14]], m[o[15]]);
    }
    for (int i = 0; i < 8; i++) s->h[i] ^= v[i] ^ v[i + 8];
    crypto_wipe(v, sizeof v), crypto_wipe(m, sizeof m);
}
static void b2s_add(struct b2s *s, const void *in, size_t n)
{
    const uint8_t *p = in;
    while (n) {
        if (s->n == 64) s->t += 64, b2s_block(s, 0), s->n = 0; /* the last block is a different one: only when more comes */
        size_t k = 64 - (size_t)s->n;
        if (k > n) k = n;
        memcpy(s->b + s->n, p, k), s->n += (int)k, p += k, n -= k;
    }
}
static void b2s_start(struct b2s *s, int len, const void *k, int klen)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 8; i++) s->h[i] = iv[i];
    s->h[0] ^= 0x01010000u ^ (uint32_t)klen << 8 ^ (uint32_t)len, s->len = len;
    if (klen) memcpy(s->b, k, (size_t)klen), s->n = 64;
}
static void b2s_end(struct b2s *s, uint8_t *out)
{
    s->t += (uint64_t)s->n;
    memset(s->b + s->n, 0, (size_t)(64 - s->n));
    b2s_block(s, 1);
    for (int i = 0; i < s->len; i++) out[i] = (uint8_t)(s->h[i >> 2] >> 8 * (i & 3));
    crypto_wipe(s, sizeof *s);
}
void blake2s(uint8_t *out, int len, const void *k, int klen, const void *in, size_t n)
{
    struct b2s s;
    b2s_start(&s, len, k, klen), b2s_add(&s, in, n), b2s_end(&s, out);
}

/* ------------------------------------------------ the pieces of the handshake */
static void hash2(uint8_t out[32], const void *a, size_t an, const void *b, size_t bn)
{
    struct b2s s;
    b2s_start(&s, 32, 0, 0), b2s_add(&s, a, an), b2s_add(&s, b, bn), b2s_end(&s, out);
}
static void mix(uint8_t h[32], const void *b, size_t n) { hash2(h, h, 32, b, n); }
static void hmac(uint8_t out[32], const uint8_t k[32], const void *in, size_t n)
{
    struct b2s s;
    uint8_t pad[64], t[32];
    for (int i = 0; i < 64; i++) pad[i] = (i < 32 ? k[i] : 0) ^ 0x36;
    b2s_start(&s, 32, 0, 0), b2s_add(&s, pad, 64), b2s_add(&s, in, n), b2s_end(&s, t);
    for (int i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
    b2s_start(&s, 32, 0, 0), b2s_add(&s, pad, 64), b2s_add(&s, t, 32), b2s_end(&s, out);
    crypto_wipe(pad, 64), crypto_wipe(t, 32);
}
/* up to three keys out of what is known so far and something new */
static void kdf(uint8_t *a, uint8_t *b, uint8_t *c, const uint8_t ck[32], const void *in, size_t n)
{
    uint8_t t[32], o[33];
    uint8_t *out[] = {a, b, c};
    hmac(t, ck, in, n);
    for (int i = 0; i < 3 && out[i]; i++) {
        o[i ? 32 : 0] = (uint8_t)(i + 1);
        hmac(o, t, o, i ? 33 : 1);
        memcpy(out[i], o, 32);
    }
    crypto_wipe(t, 32), crypto_wipe(o, 33);
}
static int dh(uint8_t out[32], const uint8_t priv[32], const uint8_t other[32])
{
    static const uint8_t zero[32];
    crypto_x25519(out, priv, other);
    return crypto_verify32(out, zero) ? 0 : -1;
}
static void nonce(uint8_t o[12], uint64_t n) { memset(o, 0, 4), put64(o + 4, n); }
static void lock(uint8_t *out, const uint8_t k[32], const uint8_t h[32], const void *in, size_t n)
{
    crypto_aead_ctx c;
    uint8_t o[12];
    nonce(o, 0), crypto_aead_init_ietf(&c, k, o);
    crypto_aead_write(&c, out, out + n, h, 32, in, n);
    crypto_wipe(&c, sizeof c);
}
static int unlock(uint8_t *out, const uint8_t k[32], const uint8_t h[32], const uint8_t *in, size_t n)
{
    crypto_aead_ctx c;
    uint8_t o[12];
    nonce(o, 0), crypto_aead_init_ietf(&c, k, o);
    int bad = crypto_aead_read(&c, out, in + n, h, 32, in, n);
    crypto_wipe(&c, sizeof c);
    return bad;
}
static int newer(const uint8_t a[12], const uint8_t b[12]) { return memcmp(a, b, 12) > 0; }

/* ------------------------------------------------------------- peers */
void wg_init(const uint8_t k[32])
{
    static const char name[] = "Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s", id[] = "WireGuard v1 zx2c4 Jason@zx2c4.com";
    memcpy(key, k, 32), crypto_x25519_public_key(pub, key);
    blake2s(start_ck, 32, 0, 0, name, sizeof name - 1);
    hash2(start_h, start_ck, 32, id, sizeof id - 1);
    hash2(my_mac_key, "mac1----", 8, pub, 32), hash2(my_cookie_key, "cookie--", 8, pub, 32);
    secret_at = -1000000;
}
void wg_wipe(void)
{
    for (int i = 0; i < wg_top; i++) if (wg_peers[i]) wg_del(wg_peers[i]);
    crypto_wipe(key, 32), crypto_wipe(secret, 32);
}
struct wg_peer *wg_find(const uint8_t k[32])
{
    for (int i = 0; i < wg_top; i++) if (wg_peers[i] && !memcmp(wg_peers[i]->pub, k, 32)) return wg_peers[i];
    return 0;
}
struct wg_peer *wg_add(const uint8_t k[32])
{
    int at = 0;
    while (at < WG_PEERS && wg_peers[at]) at++;
    struct wg_peer *p = at < WG_PEERS && memcmp(k, pub, 32) ? calloc(1, sizeof *p) : 0;
    if (!p) return 0;
    memcpy(p->pub, k, 32), p->slot = (uint16_t)at;
    if (dh(p->ss, key, k)) return free(p), (struct wg_peer *)0;
    hash2(p->mac_key, "mac1----", 8, k, 32), hash2(p->cookie_key, "cookie--", 8, k, 32);
    p->said = p->heard = p->cookie_at = -1000000;
    if (at >= wg_top) wg_top = at + 1;
    return wg_peers[at] = p;
}
void wg_del(struct wg_peer *p)
{
    wg_peers[p->slot] = 0;
    while (wg_top && !wg_peers[wg_top - 1]) wg_top--;
    crypto_wipe(p, sizeof *p);
    free(p);
}
/* The number the other side puts on what it sends here: the last bits say
 * whose it is, the rest is random. */
static uint32_t number(const struct wg_peer *p)
{
    uint32_t n;
    do rnd(&n, 4), n = (n & ~(uint32_t)WG_SLOT) | p->slot;
    while (n == p->h_ours || (p->cur.ok && n == p->cur.ours) || (p->prev.ok && n == p->prev.ours) || (p->next.ok && n == p->next.ours));
    return n;
}
static struct wg_peer *owner(uint32_t n) { return (n & WG_SLOT) < WG_PEERS ? wg_peers[n & WG_SLOT] : 0; }
static void timer(int64_t *t, int64_t when) { *t = when, wg_sooner(when); }
static int jitter(void) { uint8_t r; rnd(&r, 1); return r + (r >> 2); } /* up to a third of a second */

static void crossed(struct wg_peer *p, int64_t now) { if (p->alive) timer(&p->t_alive, now + p->alive * 1000); }
static void sent_any(struct wg_peer *p, int64_t now) { p->t_answer = 0, crossed(p, now); }
static void got_any(struct wg_peer *p, int64_t now) { p->t_new = 0, crossed(p, now); }

static void add_macs(struct wg_peer *p, uint8_t *m, int n, int64_t now)
{
    blake2s(m + n, 16, p->mac_key, 32, m, (size_t)n);
    memcpy(p->mac1, m + n, 16), p->has_mac1 = 1;
    if (now - p->cookie_at < COOKIE_FOR) blake2s(m + n + 16, 16, p->cookie, 16, m, (size_t)n + 16);
    else memset(m + n + 16, 0, 16);
}

/* ---------------------------------------------------------- handshake */
static void hello(struct wg_peer *p, int64_t now)
{
    uint8_t m[148] = {M_FIRST}, k[32], s[32], t[12];
    if (now - p->said < RETRY_AFTER || !p->ep.port) return;
    p->said = now;
    memcpy(p->ck, start_ck, 32), memcpy(p->h, start_h, 32), mix(p->h, p->pub, 32);
    p->h_ours = number(p), put32(m + 4, p->h_ours);
    rnd(p->e, 32), crypto_x25519_public_key(m + 8, p->e);
    kdf(p->ck, 0, 0, p->ck, m + 8, 32), mix(p->h, m + 8, 32);
    if (dh(s, p->e, p->pub)) return;
    kdf(p->ck, k, 0, p->ck, s, 32);
    lock(m + 40, k, p->h, pub, 32), mix(p->h, m + 40, 48);
    kdf(p->ck, k, 0, p->ck, p->ss, 32);
    /* The time, in steps of 1/64 s. It never goes back while this runs: the
     * other side takes an older one for a copy. */
    int64_t w = wall() * 1000000 & ~0xffffffLL;
    if (w <= stamp_last) w = stamp_last + 0x1000000;
    stamp_last = w;
    uint64_t sec = 0x400000000000000aULL + (uint64_t)(w / 1000000000);
    uint32_t ns = (uint32_t)(w % 1000000000);
    for (int i = 0; i < 8; i++) t[i] = (uint8_t)(sec >> (56 - 8 * i));
    for (int i = 0; i < 4; i++) t[8 + i] = (uint8_t)(ns >> (24 - 8 * i));
    lock(m + 88, k, p->h, t, 12), mix(p->h, m + 88, 28);
    crypto_wipe(k, 32), crypto_wipe(s, 32);
    add_macs(p, m, 116, now);
    p->hs = HS_SENT;
    sent_any(p, now);
    wg_emit(&p->ep, m, 148);
    p->tx += 148;
    timer(&p->t_retry, now + RETRY_AFTER + jitter());
}
static void ask_new(struct wg_peer *p, int64_t now) { p->tries = 0, hello(p, now); }

static void keys_from(struct wg_peer *p, int mine, int64_t now)
{
    struct wg_key k = {.ok = 1, .mine = (uint8_t)mine, .ours = p->h_ours, .theirs = p->h_theirs, .born = now};
    if (mine) kdf(k.send, k.recv, 0, p->ck, 0, 0);
    else kdf(k.recv, k.send, 0, p->ck, 0, 0);
    p->hs = HS_NONE, p->h_ours = 0;
    crypto_wipe(p->e, 32), crypto_wipe(p->re, 32), crypto_wipe(p->ck, 32), crypto_wipe(p->h, 32);
    if (mine) {
        p->prev = p->next.ok ? p->next : p->cur;
        crypto_wipe(&p->next, sizeof p->next);
        p->cur = k;
    } else { /* it counts only when the other side shows that it has the keys too */
        p->next = k;
        crypto_wipe(&p->prev, sizeof p->prev);
    }
    crypto_wipe(&k, sizeof k);
    timer(&p->t_zero, now + 3 * REJECT_AFTER);
}
static void complete(struct wg_peer *p)
{
    p->t_retry = 0, p->tries = 0, p->late = 0;
    p->wall = wall() / 1000;
}
static void keepalive(struct wg_peer *p, int64_t now)
{
    uint8_t m[WG_HEAD + WG_TAG];
    struct wg_job j;
    if (!wg_send_start(p, &j, now)) return;
    wg_seal(&j, m, 0);
    wg_emit(&p->ep, m, sizeof m);
    crypto_wipe(&j, sizeof j);
    wg_send_done(p, sizeof m, 0, now);
}

/* The first message: somebody wants to talk. Nothing is answered to who does
 * not know the public key of this PC and is not a known peer. */
static struct wg_peer *on_first(const uint8_t *m, const struct ep *from, int64_t now)
{
    uint8_t ck[32], h[32], k[32], s[32], who[32], t[12], a[92] = {M_SECOND};
    struct wg_peer *p = 0;
    memcpy(ck, start_ck, 32), memcpy(h, start_h, 32), mix(h, pub, 32);
    kdf(ck, 0, 0, ck, m + 8, 32), mix(h, m + 8, 32);
    if (dh(s, key, m + 8)) goto out;
    kdf(ck, k, 0, ck, s, 32);
    if (unlock(who, k, h, m + 40, 32)) goto out;
    mix(h, m + 40, 48);
    if (!(p = wg_find(who))) goto out;
    kdf(ck, k, 0, ck, p->ss, 32);
    if (unlock(t, k, h, m + 88, 12) || !newer(t, p->stamp) || now - p->heard < 20) {
        p = 0; /* a copy of an old message, or too many at once */
        goto out;
    }
    mix(h, m + 88, 28);
    memcpy(p->stamp, t, 12), p->heard = now;
    memcpy(p->re, m + 8, 32), p->h_theirs = get32(m + 4);
    p->hs = HS_GOT, p->ep = *from;

    /* the answer */
    p->said = now;
    p->h_ours = 0, p->h_ours = number(p);
    put32(a + 4, p->h_ours), put32(a + 8, p->h_theirs);
    rnd(p->e, 32), crypto_x25519_public_key(a + 12, p->e);
    kdf(ck, 0, 0, ck, a + 12, 32), mix(h, a + 12, 32);
    if (dh(s, p->e, p->re)) goto bad;
    kdf(ck, 0, 0, ck, s, 32);
    if (dh(s, p->e, p->pub)) goto bad;
    kdf(ck, 0, 0, ck, s, 32);
    kdf(ck, s, k, ck, p->psk, 32);
    mix(h, s, 32), lock(a + 44, k, h, 0, 0);
    add_macs(p, a, 60, now);
    memcpy(p->ck, ck, 32), keys_from(p, 0, now);
    sent_any(p, now);
    wg_emit(&p->ep, a, 92);
    p->tx += 92;
out:
    crypto_wipe(ck, 32), crypto_wipe(k, 32), crypto_wipe(s, 32);
    return p;
bad:
    p->hs = HS_NONE, p = 0;
    goto out;
}
static struct wg_peer *on_second(const uint8_t *m, const struct ep *from, int64_t now)
{
    struct wg_peer *p = owner(get32(m + 8));
    uint8_t ck[32], h[32], k[32], s[32], none[1];
    if (!p || p->hs != HS_SENT || p->h_ours != get32(m + 8)) return 0;
    memcpy(ck, p->ck, 32), memcpy(h, p->h, 32);
    kdf(ck, 0, 0, ck, m + 12, 32), mix(h, m + 12, 32);
    if (dh(s, p->e, m + 12)) goto bad;
    kdf(ck, 0, 0, ck, s, 32);
    if (dh(s, key, m + 12)) goto bad;
    kdf(ck, 0, 0, ck, s, 32);
    kdf(ck, s, k, ck, p->psk, 32);
    mix(h, s, 32);
    if (unlock(none, k, h, m + 44, 0)) goto bad;
    memcpy(p->ck, ck, 32), p->h_theirs = get32(m + 4), p->ep = *from;
    keys_from(p, 1, now), complete(p);
    goto out;
bad:
    p = 0;
out:
    crypto_wipe(ck, 32), crypto_wipe(k, 32), crypto_wipe(s, 32);
    return p;
}

/* What only the PC at this address can know: it is asked for when there are
 * too many handshakes, so that false addresses cost nothing here. */
static void cookie_for(uint8_t out[16], const struct ep *from, int64_t now)
{
    uint8_t b[18];
    if (now - secret_at > REKEY_AFTER) rnd(secret, 32), secret_at = now;
    memcpy(b, from->a, 16), b[16] = (uint8_t)(from->port >> 8), b[17] = (uint8_t)from->port;
    blake2s(out, 16, secret, 32, b, sizeof b);
}
/* ...and also for real addresses there is a limit then, 20 in one second, or
 * one PC alone could keep this one busy. A home has many addresses in IPv6. */
static int too_many(const struct ep *from, int64_t now)
{
    static struct { int64_t at; int n; } calm[256];
    uint8_t h[16];
    blake2s(h, 16, secret, 32, from->a, from->v6 ? 8 : 4);
    if (now - calm[*h].at >= 1000) calm[*h].at = now, calm[*h].n = 0;
    return ++calm[*h].n > 20;
}
void wg_handshake(uint8_t *m, int n, const struct ep *from, int64_t now)
{
    int body = n == 148 && m[0] == M_FIRST ? 116 : n == 92 && m[0] == M_SECOND ? 60 : 0;
    uint8_t mac[16], c[16];
    if (n == 64 && m[0] == M_COOKIE) {
        struct wg_peer *p = owner(get32(m + 4));
        uint32_t to = get32(m + 4);
        if (!p || !p->has_mac1 || !(to == p->h_ours || (p->next.ok && to == p->next.ours) || (p->cur.ok && to == p->cur.ours))) return;
        if (crypto_aead_unlock(c, m + 48, p->cookie_key, m + 8, p->mac1, 16, m + 32, 16)) return;
        memcpy(p->cookie, c, 16), p->cookie_at = now, p->has_mac1 = 0;
        return;
    }
    if (!body) return;
    blake2s(mac, 16, my_mac_key, 32, m, (size_t)body);
    if (crypto_verify16(mac, m + body)) return;
    if (now - second_at >= 1000) second_at = now, second_n = 0;
    if (++second_n > BUSY) busy_until = now + 1000;
    if (now < busy_until) {
        cookie_for(c, from, now);
        blake2s(mac, 16, c, 16, m, (size_t)body + 16);
        if (crypto_verify16(mac, m + body + 16)) {
            uint8_t r[64] = {M_COOKIE};
            memcpy(r + 4, m + 4, 4), rnd(r + 8, 24);
            crypto_aead_lock(r + 32, r + 48, my_cookie_key, r + 8, m + body, 16, c, 16);
            wg_emit(from, r, 64);
            return;
        }
        if (too_many(from, now)) return;
    }
    struct wg_peer *p = m[0] == M_FIRST ? on_first(m, from, now) : on_second(m, from, now);
    if (!p) return;
    if (m[0] == M_SECOND) keepalive(p, now); /* shows at once that the keys work */
    p->rx += (uint64_t)n;
    got_any(p, now);
}

/* --------------------------------------------------------------- data */
int wg_send_start(struct wg_peer *p, struct wg_job *j, int64_t now)
{
    struct wg_key *k = &p->cur;
    if (!k->ok || now - k->born >= REJECT_AFTER || k->next >= MAX_MESSAGES) {
        ask_new(p, now);
        return 0;
    }
    memcpy(j->key, k->send, 32), j->n = k->next++, j->index = k->theirs;
    return 1;
}
void wg_seal(const struct wg_job *j, uint8_t *m, int n)
{
    crypto_aead_ctx c;
    uint8_t o[12];
    put32(m, M_DATA), put32(m + 4, j->index), put64(m + 8, j->n);
    nonce(o, j->n), crypto_aead_init_ietf(&c, j->key, o);
    crypto_aead_write(&c, m + WG_HEAD, m + WG_HEAD + n, 0, 0, m + WG_HEAD, (size_t)n);
    crypto_wipe(&c, sizeof c);
}
void wg_send_done(struct wg_peer *p, int n, int data, int64_t now)
{
    p->tx += (uint64_t)n;
    sent_any(p, now);
    if (data && !p->t_new) timer(&p->t_new, now + ANSWER_AFTER + RETRY_AFTER + jitter());
    if (p->cur.ok && (p->cur.next > REKEY_MESSAGES || (p->cur.mine && now - p->cur.born >= REKEY_AFTER))) ask_new(p, now);
}
static struct wg_key *key_of(uint32_t index, struct wg_peer **who)
{
    struct wg_peer *p = owner(index);
    struct wg_key *k = !p ? 0 : p->cur.ok && p->cur.ours == index ? &p->cur : p->next.ok && p->next.ours == index ? &p->next :
                       p->prev.ok && p->prev.ours == index ? &p->prev : 0;
    *who = p;
    return k;
}
int wg_recv_start(const uint8_t *m, int n, struct wg_job *j, int64_t now)
{
    struct wg_peer *p;
    if (n < WG_HEAD + WG_TAG || get32(m) != M_DATA) return 0;
    j->index = get32(m + 4), j->n = get64(m + 8);
    struct wg_key *k = key_of(j->index, &p);
    if (!k || now - k->born >= REJECT_AFTER || j->n >= MAX_MESSAGES) return 0;
    memcpy(j->key, k->recv, 32);
    return 1;
}
int wg_open(const struct wg_job *j, uint8_t *m, int n)
{
    crypto_aead_ctx c;
    uint8_t o[12];
    n -= WG_HEAD + WG_TAG;
    nonce(o, j->n), crypto_aead_init_ietf(&c, j->key, o);
    int bad = crypto_aead_read(&c, m + WG_HEAD, m + WG_HEAD + n, 0, 0, m + WG_HEAD, (size_t)n);
    crypto_wipe(&c, sizeof c);
    return bad ? -1 : n;
}
/* Every number is good once, and not when it is far behind. */
static int first_time(struct wg_key *k, uint64_t n)
{
    n++;
    if (n + WG_WINDOW - 32 < k->top) return 0;
    if (n > k->top) {
        uint64_t from = k->top >> 5, d = (n >> 5) - from;
        for (uint64_t i = 1; i <= d && i <= WG_WINDOW / 32; i++) k->seen[(from + i) % (WG_WINDOW / 32)] = 0;
        k->top = n;
    }
    uint32_t *w = &k->seen[(n >> 5) % (WG_WINDOW / 32)], bit = 1u << (n & 31);
    if (*w & bit) return 0;
    *w |= bit;
    return 1;
}
/* Only a packet that opened gets here. Returns whose it is when it is new. */
struct wg_peer *wg_recv_done(const struct wg_job *j, int n, int data, const struct ep *from, int64_t now)
{
    struct wg_peer *p;
    struct wg_key *k = key_of(j->index, &p);
    if (!k || crypto_verify32(k->recv, j->key) || !first_time(k, j->n)) return 0;
    p->ep = *from; /* WireGuard follows a peer that changes address */
    if (k == &p->next) {
        p->prev = p->cur, p->cur = p->next;
        crypto_wipe(&p->next, sizeof p->next);
        complete(p);
    }
    if (!p->late && p->cur.ok && p->cur.mine && now - p->cur.born >= REJECT_AFTER - ANSWER_AFTER - RETRY_AFTER) p->late = 1, ask_new(p, now);
    got_any(p, now);
    p->rx += (uint64_t)n;
    if (data) {
        if (!p->t_answer) timer(&p->t_answer, now + ANSWER_AFTER);
        else p->again = 1;
    }
    return p;
}

/* ------------------------------------------------------------- timers */
void wg_alive(struct wg_peer *p, int seconds, int64_t now)
{
    int hi = seconds && !p->alive;
    p->alive = (uint8_t)seconds;
    if (!seconds) p->t_alive = 0;
    if (hi) {
        /* asked for on purpose, on a path that was just found: no waiting for
         * the pause between two attempts */
        if (!p->cur.ok || now - p->cur.born >= REJECT_AFTER) p->said = now - RETRY_AFTER;
        crossed(p, now), keepalive(p, now);
    }
}
void wg_rest(struct wg_peer *p) { p->t_retry = p->t_new = p->t_answer = 0; }

int64_t wg_timers(int64_t now)
{
    int64_t next = now + 3600000;
    for (int i = 0; i < wg_top; i++) if (wg_peers[i]) {
        struct wg_peer *p = wg_peers[i];
        if (p->t_retry && now >= p->t_retry) {
            p->t_retry = 0;
            if (++p->tries <= MAX_TRIES) hello(p, now);
            else p->t_answer = 0;
        }
        if (p->t_answer && now >= p->t_answer) {
            int more = p->again;
            p->t_answer = 0, p->again = 0;
            keepalive(p, now);
            if (more) p->t_answer = now + ANSWER_AFTER;
        }
        if (p->t_new && now >= p->t_new) p->t_new = 0, ask_new(p, now);
        if (p->t_alive && now >= p->t_alive) p->t_alive = now + p->alive * 1000, keepalive(p, now);
        if (p->t_zero && now >= p->t_zero) {
            p->t_zero = 0, p->hs = HS_NONE;
            crypto_wipe(&p->cur, sizeof p->cur), crypto_wipe(&p->prev, sizeof p->prev), crypto_wipe(&p->next, sizeof p->next);
            crypto_wipe(p->e, 32), crypto_wipe(p->ck, 32);
        }
        int64_t t[] = {p->t_retry, p->t_answer, p->t_new, p->t_alive, p->t_zero};
        for (int k = 0; k < 5; k++) if (t[k] && t[k] < next) next = t[k];
    }
    return next;
}
