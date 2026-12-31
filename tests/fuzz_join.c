/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What somebody outside can send before getting in: codes that are pasted, and
 * the packets of a request, damaged or made up. Built with the sanitizers. */
#define main elod_main
#include "../src/elod.c"
#undef main
#include <assert.h>
static void who_am_i(uint8_t n)
{
    memset(key, n, 32), memset(once, n + 100, 32);
    crypto_x25519_public_key(pub, key), crypto_x25519_public_key(once_pub, once);
    derive(pub, my_id, &my_ip, &my_under, my_mac);
    me = (struct card){.port = 24601, .n = 1, .stamp = 7};
    memcpy(me.pub, pub, 32), snprintf(me.name, sizeof me.name, "PC %d", n);
    me.c[0].kind = K_V4, ep_parse(&me.c[0].e, "8.8.4.4", 24601);
    card_sign(&me, key);
}
static const char *paste_(const char *s) { static char b[4000]; snprintf(b, sizeof b, "%s", s); return paste(b); }
int main(void)
{
    static struct net owner, guest;
    char code[CODE_MAX], inv[CODE_MAX], rep[CODE_MAX], x[CODE_MAX];
    int opened = 0, asked = 0, faces = 0;
    srand(7);
    snprintf(state_path, sizeof state_path, "/dev/null/none"), verbose = -1; /* nothing is saved, nothing is said */
    for (int i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    for (int i = 0; i < MAX_TCP; i++) tcps[i].fd = -1;
    now = 100000, ready = have_card = 1; /* off: no packet leaves this PC */
    mine_photo = calloc(1, sizeof *mine_photo), memset(mine_photo->rgb, 77, PHOTO_BYTES), photo_id(mine_photo);

    /* The largest confirmation must survive a round trip through the text format. */
    uint8_t largest[BLOB_MAX], decoded[BLOB_MAX];
    rnd(largest, sizeof largest);
    code_write(largest, sizeof largest, x);
    assert(code_read(decoded, x) == BLOB_MAX && !memcmp(decoded, largest, sizeof largest));

    who_am_i(2), guest_code(code);
    who_am_i(1), assert(!net_create("Rede")), assert(!invite_code(&nets[0], code, inv));
    owner = nets[0], memset(&nets[0], 0, sizeof *nets), peers_sync();
    who_am_i(3), assert(!strcmp(paste_(inv), "other_code"));
    who_am_i(2);
    for (int i = 0; i < 100000; i++) { /* the sum at the end is right, the rest is not */
        uint8_t b[BLOB_MAX];
        int n = code_read(b, inv);
        for (int k = rand() % 4; k >= 0; k--) b[1 + rand() % (n - 1)] ^= (uint8_t)(1 << rand() % 8);
        if (rand() % 3 == 0) n = 2 + rand() % (n - 2);
        if (rand() % 9 == 0) b[0] = (uint8_t)(rand() % 13);
        uint8_t first[BLOB_MAX]; code_read(first, inv);
        if (!memcmp(first, b, (size_t)n)) continue;
        code_write(b, n, x);
        opened += !paste_(x);
        char y[CODE_MAX];
        assert(invite_code(&owner, x, y) || b[0] == C_CODE);
    }
    assert(!opened && !paste_(inv) && nets[0].tagged && nets[0].state == N_JOIN);
    reply_code(&nets[0], rep), guest = nets[0];

    uint8_t good[3][1400], k[32], d[17 + PHOTO_PART];
    int len[3];
    memset(good, 0, sizeof good);
    good[0][4] = 3, len[0] = 8 + seal(&guest, good[0] + 8);
    who_am_i(1), nets[0] = owner, memset(peers, 0, sizeof peers), peers_sync();
    seal_key(guest.secret, &guest, k);
    memcpy(d, mine_photo->id, 16), d[16] = 0, memcpy(d + 17, mine_photo->rgb, PHOTO_PART);
    len[1] = knock(&guest, guest.tag, k, 5, d, sizeof d, good[1]);
    uint8_t h[20]; memcpy(h, mine_photo->id, 16), put32(h + 16, 255);
    len[2] = knock(&guest, guest.tag, k, 4, h, sizeof h, good[2]);
    struct ep from; ep_parse(&from, "8.8.8.8", 999);
    for (int i = 0; i < 600000; i++) {
        int w = rand() % 3, n = len[w];
        uint8_t *b = malloc((size_t)n); /* a read past the end is seen */
        memcpy(b, good[w], (size_t)n);
        for (int j = rand() % 4; j >= 0; j--) b[8 + rand() % (n - 8)] ^= (uint8_t)(1 << rand() % 8);
        if (rand() % 3 == 0) n = 9 + rand() % (n - 9);
        if (rand() % 5 == 0) b[4] = (uint8_t)(3 + rand() % 3);
        int same = n == len[w] && !memcmp(b, good[w], (size_t)n);
        if (n < len[w]) b = realloc(b, (size_t)n);
        if (!same) on_knock(b, n, &from);
        free(b);
        for (int j = 0; j < MAX_ASK; j++) asked += nets[0].ask[j].used;
        now += 3, ask_tick(&nets[0]);
    }
    assert(!asked);
    on_knock(good[0], len[0], &from);
    struct ask *a = &nets[0].ask[0];
    assert(a && !strcmp(a->card.name, "PC 2") && a->missing == PHOTO_ALL && nets[0].n == 1);
    on_knock(good[2], len[2], &from); /* its own kind of message, sent back to it: means nothing here */
    for (int i = 0; i < PHOTO_PARTS; i++) {
        d[16] = (uint8_t)i, memcpy(d + 17, mine_photo->rgb + PHOTO_PART * i, PHOTO_PART);
        int n = knock(&guest, guest.tag, k, 5, d, sizeof d, good[1]);
        on_knock(good[1], n, &from), on_knock(good[1], n, &from), faces++;
    }
    assert(!a->missing && a->photo && !memcmp(a->photo->rgb, mine_photo->rgb, PHOTO_BYTES) && ask_photo(a) == a->photo);
    ask_clear(a), assert(!paste_(rep) && nets[0].ask[0].used && nets[0].n == 1 && !peers[0].used); /* a reply lets nobody in */
    nets[0].ask[0].refused = 1, on_knock(good[0], len[0], &from), assert(nets[0].ask[0].refused);
    ask_clear(&nets[0].ask[0]);

    /* the card of a member as others pass it on: nothing in it can be changed */
    uint8_t m[1 + CARD_SIGNED + 1] = {'M'};
    who_am_i(2);
    int cn = 1 + card_signed(&me, m + 1), took = 0;
    who_am_i(1), net_leave(&nets[0]), assert(!net_create("Rede"));
    for (int i = 2; i < 4; i++) memset(k, i, 32), crypto_x25519_public_key(nets[0].m[nets[0].n++], k);
    roster_sign(&nets[0]), peers_sync();
    struct peer *two = &peers[0], *three = &peers[1];
    assert(two->used && three->used && two->admitted && !two->card.n);
    for (int i = 0; i < 20000; i++) {
        int n = cn;
        uint8_t *b = malloc(CARD_SIGNED + 2);
        memcpy(b, m, (size_t)n);
        for (int j = rand() % 4; j >= 0; j--) b[1 + rand() % (n - 1)] ^= (uint8_t)(1 << rand() % 8);
        if (rand() % 3 == 0) n = 1 + rand() % (CARD_SIGNED + 1);
        if (n > cn || !memcmp(b, m, (size_t)cn)) n = cn - 1;
        b = realloc(b, (size_t)n); /* a read past the end is seen */
        ctl_in(three->under, b, n), took += two->card.n;
        free(b);
    }
    assert(!took), m[0] = 'H', ctl_in(three->under, m, cn), assert(!two->card.n); /* the third one says that it is the second */
    m[0] = 'M', ctl_in(three->under, m, cn), assert(!strcmp(two->card.name, "PC 2") && two->card.signed_);
    printf("cards: 20000 changed ones, %d taken\n", took);
    net_leave(&nets[0]), nets[0] = owner, peers_sync(), rnd(nets[0].secret, 16);
    on_knock(good[0], len[0], &from), assert(!nets[0].ask[0].used && !strcmp(paste_(rep), "old")); /* cancelled */
    printf("join: 100000 codes and 600000 packets, %d opened, %d let through, photo in %d parts\n", opened, asked, faces);
    net_leave(&nets[0]), free(mine_photo);
    return 0;
}
