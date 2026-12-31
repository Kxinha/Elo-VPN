/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* code.c: addresses, the card of a PC (its public key and where to look for
 * it) and the text form of the codes friends send each other. */
#include "os.h"
#include "elo.h"
#include "../vendor/monocypher.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Everything about a PC comes from its key, so nobody can pick the address
 * of somebody else. */
void derive(const uint8_t k[32], uint8_t id[4], uint32_t *ip, uint32_t *under, uint8_t mac[6])
{
    uint8_t h[32];
    crypto_blake2b(h, 32, k, 32);
    memcpy(id, h, 4);
    uint32_t low = (uint32_t)h[4] << 8 | (1 + h[5] % 254);
    *ip = 10u << 24 | 66u << 16 | low;
    *under = 198u << 24 | 18u << 16 | low;
    mac[0] = 2, memcpy(mac + 1, h + 6, 5);
}
/* The IPv6 address inside the network: a private prefix (fd00::/8) and the id,
 * which also comes from the key and which no two members share. */
void addr6(const uint8_t id[4], uint8_t a[16])
{
    static const uint8_t prefix[16] = {0xfd, 0x66, 0x0e, 0x10};
    memcpy(a, prefix, 16), memcpy(a + 12, id, 4);
}

int ep_same_ip(const struct ep *x, const struct ep *y)
{
    return x->v6 == y->v6 && !memcmp(x->a, y->a, x->v6 ? 16 : 4);
}
int ep_eq(const struct ep *x, const struct ep *y) { return x->port == y->port && ep_same_ip(x, y); }
socklen_t ep_sa(const struct ep *e, struct sockaddr_storage *ss)
{
    memset(ss, 0, sizeof *ss);
    if (e->v6) {
        struct sockaddr_in6 *s = (void *)ss;
        s->sin6_family = AF_INET6, s->sin6_port = htons(e->port);
        memcpy(&s->sin6_addr, e->a, 16);
        return sizeof *s;
    }
    struct sockaddr_in *s = (void *)ss;
    s->sin_family = AF_INET, s->sin_port = htons(e->port);
    memcpy(&s->sin_addr, e->a, 4);
    return sizeof *s;
}
int ep_from_sa(struct ep *e, const void *sa)
{
    memset(e, 0, sizeof *e);
    if (((const struct sockaddr *)sa)->sa_family == AF_INET6) {
        const struct sockaddr_in6 *s = sa;
        static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        e->port = ntohs(s->sin6_port);
        if (!memcmp(&s->sin6_addr, mapped, 12)) memcpy(e->a, (const uint8_t *)&s->sin6_addr + 12, 4);
        else e->v6 = 1, memcpy(e->a, &s->sin6_addr, 16);
        return 0;
    }
    if (((const struct sockaddr *)sa)->sa_family != AF_INET) return -1;
    const struct sockaddr_in *s = sa;
    e->port = ntohs(s->sin_port);
    memcpy(e->a, &s->sin_addr, 4);
    return 0;
}
int ep_parse(struct ep *e, const char *ip, int port)
{
    memset(e, 0, sizeof *e);
    if (port < 0 || port > 65535) return -1;
    e->port = (uint16_t)port;
    if (inet_pton(AF_INET, ip, e->a) == 1) return 0;
    e->v6 = 1;
    return inet_pton(AF_INET6, ip, e->a) == 1 ? 0 : -1;
}
const char *ep_ip(const struct ep *e)
{
    static char b[INET6_ADDRSTRLEN];
    return inet_ntop(e->v6 ? AF_INET6 : AF_INET, e->a, b, sizeof b) ? b : "?";
}
int ep_public(const struct ep *e)
{
    const uint8_t *a = e->a;
    if (e->v6) return (a[0] & 0xe0) == 0x20;
    if (a[0] == 0 || a[0] == 10 || a[0] == 127 || a[0] >= 224) return 0;
    if (a[0] == 100 && (a[1] & 0xc0) == 64) return 0;
    if (a[0] == 169 && a[1] == 254) return 0;
    if (a[0] == 172 && (a[1] & 0xf0) == 16) return 0;
    if (a[0] == 192 && a[1] == 168) return 0;
    if (a[0] == 198 && (a[1] & 0xfe) == 18) return 0;
    return 1;
}

/* A name comes from another person: valid UTF-8, no control characters, no
 * characters that reorder the text around it. */
void text_clean(char *s, size_t max, int message)
{
    unsigned char *r = (unsigned char *)s, *w = r, *last = r + max;
    while (*r) {
        int n = *r < 0x80 ? 1 : *r >= 0xc2 && *r < 0xe0 ? 2 : *r >= 0xe0 && *r < 0xf0 ? 3 : *r >= 0xf0 && *r < 0xf5 ? 4 : 0;
        unsigned v = n == 1 ? *r : n ? *r & (0x7fu >> n) : 0;
        int ok = n > 0;
        for (int i = 1; i < n && ok; i++) {
            if ((r[i] & 0xc0) != 0x80) ok = 0;
            else v = v << 6 | (r[i] & 0x3f);
        }
        if (!ok) {
            r++;
            continue;
        }
        if ((n == 3 && v < 0x800) || (n == 4 && (v < 0x10000 || v > 0x10ffff)) || (v >= 0xd800 && v < 0xe000)) v = 0;
        if ((v < 32 && !(message && v == '\n')) || (v >= 127 && v < 160) || (!message && v >= 0x200b && v <= 0x200f) || (v >= 0x2028 && v <= 0x202e) ||
            (v >= 0x2060 && v <= 0x206f) || v == 0xfeff) {
            r += n;
            continue;
        }
        if (w + n > last) break;
        memmove(w, r, (size_t)n);
        w += n, r += n;
    }
    *w = 0;
    while (w > (unsigned char *)s && (w[-1] == ' ' || w[-1] == '\n')) *--w = 0;
}
void name_clean(char *s) { text_clean(s, NAME_MAX_LEN, 0); }
void file_clean(char *s, size_t max)
{
    char *b = s;
    text_clean(s, max, 0);
    for (char *c = s; *c; c++) if (*c == '/' || *c == '\\') b = c + 1;
    memmove(s, b, strlen(b) + 1);
    for (char *c = s; *c; c++) if (strchr(":*?\"<>|", *c)) *c = '_'; /* not allowed on Windows */
    if (*s == '.') *s = '_'; /* no hidden files, and no ".." */
    for (size_t n = strlen(s); n && (s[n - 1] == '.' || s[n - 1] == ' ');) s[--n] = 0;
    if (!*s) strcpy(s, "file");
#ifdef _WIN32
    /* aux.c, nul.txt: names that Windows keeps for its devices */
    static const char *const device[] = {"con", "prn", "aux", "nul", "com", "lpt"};
    size_t n = strcspn(s, ".");
    while (n && s[n - 1] == ' ') n--;
    for (int i = 0; i < 6; i++) if (!_strnicmp(s, device[i], 3) && (i < 4 ? n == 3 : (n == 4 || n == 5) && !isalpha((uint8_t)s[3]))) {
        if (strlen(s) < max) memmove(s + 1, s, strlen(s) + 1);
        *s = '_';
        break;
    }
#endif
}

struct wr { uint8_t *b; int n; };
static void w8(struct wr *w, unsigned v) { w->b[w->n++] = (uint8_t)v; }
static void w16(struct wr *w, unsigned v) { w8(w, v >> 8), w8(w, v); }
static void wmem(struct wr *w, const void *p, int n) { memcpy(w->b + w->n, p, (size_t)n), w->n += n; }
struct rd { const uint8_t *b; int n, at, bad; };
static unsigned r8(struct rd *r) { return r->at < r->n ? r->b[r->at++] : (r->bad = 1, 0u); }
static unsigned r16(struct rd *r) { unsigned h = r8(r); return h << 8 | r8(r); }
static void rmem(struct rd *r, void *p, int n)
{
    if (r->n - r->at < n) r->bad = 1;
    else memcpy(p, r->b + r->at, (size_t)n), r->at += n;
}

int card_pack(const struct card *c, uint8_t out[CARD_MAX])
{
    struct wr w = {out, 0};
    w8(&w, 1), w8(&w, c->flags), w16(&w, (uint16_t)c->delta), w16(&w, c->port), w16(&w, c->tcp);
    w16(&w, c->stamp >> 16), w16(&w, c->stamp & 0xffff);
    wmem(&w, c->pub, 32);
    w8(&w, c->n);
    for (int i = 0; i < c->n; i++) {
        w8(&w, c->c[i].kind | (c->c[i].e.v6 ? 0x80u : 0));
        wmem(&w, c->c[i].e.a, c->c[i].e.v6 ? 16 : 4);
        w16(&w, c->c[i].e.port);
    }
    int n = (int)strlen(c->name);
    w8(&w, (unsigned)n), wmem(&w, c->name, n);
    return w.n;
}
int card_unpack(struct card *c, const uint8_t *b, int n)
{
    struct rd r = {b, n, 0, 0};
    memset(c, 0, sizeof *c);
    if (r8(&r) != 1) return -1;
    c->flags = (uint8_t)r8(&r), c->delta = (int16_t)r16(&r);
    c->port = (uint16_t)r16(&r), c->tcp = (uint16_t)r16(&r);
    c->stamp = r16(&r) << 16, c->stamp |= r16(&r);
    rmem(&r, c->pub, 32);
    c->n = (uint8_t)r8(&r);
    if (c->n > CODE_CAND) return -1;
    for (int i = 0; i < c->n; i++) {
        unsigned k = r8(&r);
        c->c[i].kind = k & 0x7f, c->c[i].e.v6 = k >> 7;
        rmem(&r, c->c[i].e.a, k >> 7 ? 16 : 4);
        c->c[i].e.port = (uint16_t)r16(&r);
        if (c->c[i].kind < K_LAN || c->c[i].kind > K_MAPPED || !c->c[i].e.port) return -1;
        /* only real addresses of single PCs: never loopback, broadcast... */
        const uint8_t *a = c->c[i].e.a;
        if (c->c[i].kind == K_LAN ? c->c[i].e.v6 || a[0] == 127 || a[0] == 0 || a[0] >= 224
                                  : !ep_public(&c->c[i].e)) return -1;
    }
    int nn = (int)r8(&r);
    if (nn > NAME_MAX_LEN) return -1;
    rmem(&r, c->name, nn);
    if (r.bad || r.at != n || !c->port) return -1;
    name_clean(c->name);
    return 0;
}

/* A PC speaks for itself only: its addresses and its name go from friend to
 * friend with a signature of its own. The key of a PC is one for X25519. The
 * same secret also signs, as in XEdDSA: its point on the other curve, the one
 * of the two that is positive. Who checks it only needs the public key. */
static int card_text(const struct card *c, uint8_t b[10 + CARD_MAX])
{
    memcpy(b, "elo card 1", 10);
    return 10 + card_pack(c, b + 10);
}
void card_sign(struct card *c, const uint8_t key[32])
{
    static const uint8_t none[32], minus[32] = {0xec, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14, [31] = 0x10}; /* -1 */
    uint8_t m[96 + 10 + CARD_MAX], a[32], pub[32], h[64], r[32]; /* room for R and the key before the text, or for the random part */
    int n = card_text(c, m + 64);
    crypto_eddsa_trim_scalar(a, key), crypto_eddsa_scalarbase(pub, a);
    if (pub[31] >> 7) crypto_eddsa_mul_add(a, a, minus, none), pub[31] &= 0x7f;
    rnd(m + 32, 32);
    crypto_blake2b_keyed(h, 64, a, 32, m + 32, (size_t)n + 32), crypto_eddsa_reduce(r, h);
    crypto_eddsa_scalarbase(c->sig, r);
    memcpy(m, c->sig, 32), memcpy(m + 32, pub, 32);
    crypto_blake2b(h, 64, m, (size_t)n + 64), crypto_eddsa_reduce(h, h);
    crypto_eddsa_mul_add(c->sig + 32, h, a, r);
    c->signed_ = 1;
    crypto_wipe(a, 32), crypto_wipe(r, 32);
}
int card_signed(const struct card *c, uint8_t out[CARD_SIGNED])
{
    memcpy(out, c->sig, 64);
    return 64 + card_pack(c, out + 64);
}
int card_proved(struct card *c, const uint8_t *b, int n)
{
    uint8_t m[10 + CARD_MAX], pub[32];
    if (n <= 64 || n > CARD_SIGNED || card_unpack(c, b + 64, n - 64)) return -1;
    n = card_text(c, m); /* as it goes on from here: a name that had to be cleaned is not what was signed */
    crypto_x25519_to_eddsa(pub, c->pub);
    if (crypto_eddsa_check(b, pub, m, (size_t)n)) return -1;
    memcpy(c->sig, b, 64), c->signed_ = 1;
    return 0;
}

static const char b32[] = "abcdefghijklmnopqrstuvwxyz234567";
void code_write(const uint8_t *data, int n, char out[CODE_MAX])
{
    uint8_t b[BLOB_MAX + 4];
    memcpy(b, data, (size_t)n);
    crypto_blake2b(b + n, 4, b, (size_t)n);
    n += 4;
    char *o = out;
    memcpy(o, "elo-", 4), o += 4;
    unsigned acc = 0;
    int bits = 0;
    for (int i = 0; i < n; i++) {
        acc = acc << 8 | b[i], bits += 8;
        while (bits >= 5) bits -= 5, *o++ = b32[acc >> bits & 31];
    }
    if (bits) *o++ = b32[acc << (5 - bits) & 31];
    *o = 0;
}
/* Takes the code out of whatever was pasted around it: spaces, quotes, line
 * breaks. Returns its length, or -1 when there is no whole code in the text. */
int code_read(uint8_t out[BLOB_MAX], const char *t)
{
    uint8_t b[BLOB_MAX + 4], sum[4];
    int n = 0, bits = 0;
    unsigned acc = 0;
    for (;; t++) {
        if (!*t) return -1;
        if ((t[0] | 32) == 'e' && (t[1] | 32) == 'l' && (t[2] | 32) == 'o' && t[3] == '-') break;
    }
    for (t += 4; *t; t++) {
        int ch = *t >= 'A' && *t <= 'Z' ? *t + 32 : *t, v;
        if (ch >= 'a' && ch <= 'z') v = ch - 'a';
        else if (ch >= '2' && ch <= '7') v = ch - '2' + 26;
        else if (ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') continue;
        else break;
        acc = acc << 5 | (unsigned)v, bits += 5;
        if (bits >= 8) {
            if (n >= (int)sizeof b) break;
            bits -= 8, b[n++] = (uint8_t)(acc >> bits);
        }
    }
    /* words typed after the code also look like base32: find where it ends */
    /* Bound the work on long, damaged codes with trailing text. */
    for (int tail = 0; n > 36 && tail <= 330; n--, tail++) { /* the shortest code is a key */
        crypto_blake2b(sum, 4, b, (size_t)(n - 4));
        if (!memcmp(sum, b + n - 4, 4)) return memcpy(out, b, (size_t)(n - 4)), n - 4;
    }
    return -1;
}
