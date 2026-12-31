/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* wg.h: the WireGuard protocol for systems whose kernel does not bring it. */
#ifndef ELO_WG_H
#define ELO_WG_H
#include "elo.h"

#define WG_HEAD 16      /* before the encrypted part of a packet */
#define WG_TAG 16       /* after it */
#define WG_WINDOW 2048  /* how late a packet may come, in packets */

struct wg_key {
    uint8_t send[32], recv[32], ok, mine; /* mine: this side started the handshake */
    uint32_t ours, theirs;
    int64_t born;
    uint64_t next, top;
    uint32_t seen[WG_WINDOW / 32];
};
struct wg_peer {
    uint8_t pub[32], ss[32], psk[32], mac_key[32], cookie_key[32];
    uint16_t slot;
    uint8_t alive, hs;
    struct ep ep;
    uint32_t allowed;          /* its address inside the tunnel, 0 = none */
    uint64_t rx, tx;
    int64_t wall;              /* last handshake, seconds since 1970 */
    struct wg_key cur, prev, next;
    /* the handshake in progress */
    uint8_t e[32], re[32], h[32], ck[32], stamp[12], mac1[16], cookie[16];
    uint32_t h_ours, h_theirs;
    int64_t said, heard, cookie_at;
    /* timers, 0 = off */
    int64_t t_retry, t_answer, t_new, t_zero, t_alive;
    int tries;
    uint8_t again, late, has_mac1;
};
/* what one packet needs, so that the slow part runs without the lock */
struct wg_job { uint8_t key[32]; uint64_t n; uint32_t index; };

#define WG_PEERS 512
#define WG_SLOT 1023    /* the part of an index that says whose it is */
extern struct wg_peer *wg_peers[WG_PEERS];
extern int wg_top;      /* all of them are below this place */

/* given by tunnel.c: sends a message to an address; the next timer changed */
void wg_emit(const struct ep *to, const uint8_t *b, int n);
void wg_sooner(int64_t t);

void wg_init(const uint8_t key[32]);
void wg_wipe(void);
struct wg_peer *wg_find(const uint8_t pub[32]);
struct wg_peer *wg_add(const uint8_t pub[32]);
void wg_del(struct wg_peer *p);
void wg_alive(struct wg_peer *p, int seconds, int64_t now); /* 0 = off; from 0 to more says hello at once */
void wg_rest(struct wg_peer *p);                            /* stop trying */
int64_t wg_timers(int64_t now);                             /* returns when the next one is */

int wg_send_start(struct wg_peer *p, struct wg_job *j, int64_t now); /* 0 = there is no key yet */
void wg_seal(const struct wg_job *j, uint8_t *msg, int n);           /* n bytes at msg + WG_HEAD */
void wg_send_done(struct wg_peer *p, int n, int data, int64_t now);

int wg_recv_start(const uint8_t *msg, int n, struct wg_job *j, int64_t now);
int wg_open(const struct wg_job *j, uint8_t *msg, int n);            /* length of what was inside, or -1 */
struct wg_peer *wg_recv_done(const struct wg_job *j, int n, int data, const struct ep *from, int64_t now);
void wg_handshake(uint8_t *msg, int n, const struct ep *from, int64_t now);

void blake2s(uint8_t *out, int len, const void *key, int klen, const void *in, size_t n);
#endif
