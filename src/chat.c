/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* chat.c: see chat.h. */
#include "chat.h"
#include "elo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SENDING, SENT, LOST, WAIT, GOING, REFUSED, CANCELLED, DONE, FAILED };
static const char *const state_name[] = {"sending", "sent", "lost", "wait", "going", "refused", "cancelled", "done", "failed"};
#define OPEN_FILE(i) ((i)->file && ((i)->state == WAIT || (i)->state == GOING))
#define KEEP 500             /* messages of one friend */
#define KEEP_BYTES 300000
#define OFFERS 50            /* files of one friend that wait for an answer */
#define TRIES 20             /* in some 15 seconds */

struct item {
    struct item *next;
    uint8_t key[8], token[16], mine, file, state; /* file: 1 a file, 2 the screen, 3 the use of the PC */
    uint8_t wish, admin;     /* of that use: asked for also as administrator; and it is allowed */
    int client;              /* the window that has the file */
    int64_t asked;           /* when it was asked, for what does not wait for ever */
    uint16_t port;
    int64_t at;
    uint64_t size;
    char *path;              /* where the file is on this PC, once the window said so */
    char text[];             /* or the name of the file */
};
struct out { struct out *next; int len, tries; int64_t again; uint8_t b[]; };
struct talk {
    struct talk *next;
    uint8_t id[4], seen[8][8];
    char name[NAME_MAX_LEN + 1];
    int nseen, unread, count, untold;
    size_t bytes;
    int64_t budget_at, down, told;
    double budget;
    struct item *first, *last;
    struct out *q;           /* one at a time, so that they arrive in order */
};
static struct talk *talks;
static struct { int on; uint8_t id[4]; } reading[CHAT_CLIENTS];
static int64_t now;

static struct talk *talk_of(const uint8_t id[4], const char *name)
{
    struct talk *t = talks;
    while (t && memcmp(t->id, id, 4)) t = t->next;
    if (!t && name && (t = calloc(1, sizeof *t))) memcpy(t->id, id, 4), t->next = talks, talks = t, t->budget = 50;
    if (t && name) snprintf(t->name, sizeof t->name, "%s", name);
    return t;
}
static void hex_of(char *o, const uint8_t *b, int n)
{
    for (int i = 0; i < n; i++) snprintf(o + 2 * i, 3, "%02x", b[i]);
}
static int of_hex(const char **s, uint8_t *b, int n)
{
    for (int i = 0; i < n; i++, *s += 2) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char c = (*s)[k];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return -1;
            v = v * 16 + (c <= '9' ? c - '0' : c - 'a' + 10);
        }
        b[i] = (uint8_t)v;
    }
    if (**s == ' ') ++*s;
    else if (**s) return -1;
    return 0;
}
void chat_quote(char *to, size_t cap, int *n, const char *s)
{
    for (; *s && *n < (int)cap - 32; s++) { /* there are no other control characters */
        if (*s == '"' || *s == '\\' || *s == '\n') to[(*n)++] = '\\';
        to[(*n)++] = *s == '\n' ? 'n' : *s;
    }
    to[*n] = 0;
}
int chat_path(char **at, const char *s)
{
    if (!*s || strlen(s) > CHAT_PATH) return 0;
    for (const char *c = s; *c; c++) if ((unsigned char)*c < 32 || *c == 127) return 0;
    char *p = strdup(s);
    if (p) free(*at), *at = p;
    return !!p;
}
static void item_free(struct item *i) { free(i->path), free(i); }
static void show(int client, const struct talk *t, const struct item *i)
{
    char l[2 * (CHAT_TEXT + CHAT_PATH) + 500], id[9], key[17];
    hex_of(id, t->id, 4), hex_of(key, i->key, 8);
    int n = snprintf(l, sizeof l, "chat {\"peer\":\"%s\",\"key\":\"%s\",\"mine\":%s,\"at\":%lld,\"state\":\"%s\",", id, key, i->mine ? "true" : "false", (long long)i->at, state_name[i->state]);
    if (i->file == 1) n += snprintf(l + n, sizeof l - (size_t)n, "\"size\":%llu,", (unsigned long long)i->size);
    if (i->wish) n += snprintf(l + n, sizeof l - (size_t)n, "\"wish\":true,");
    if (i->admin) n += snprintf(l + n, sizeof l - (size_t)n, "\"admin\":true,");
    if (i->port) {
        char tk[33];
        hex_of(tk, i->token, 16), n += snprintf(l + n, sizeof l - (size_t)n, "\"port\":%d,\"token\":\"%s\",", i->port, tk);
    }
    n += snprintf(l + n, sizeof l - (size_t)n, "\"%s\":\"", i->file == 3 ? "remote" : i->file == 2 ? "screen" : i->file ? "file" : "text");
    chat_quote(l, sizeof l, &n, i->text);
    if (i->path) n += snprintf(l + n, sizeof l - (size_t)n, "\",\"path\":\""), chat_quote(l, sizeof l, &n, i->path);
    strcpy(l + n, "\"}\n");
    chat_tell(client, l);
}
static void set(struct talk *t, struct item *i, int state)
{
    if (i->state == state) return;
    i->state = (uint8_t)state;
    if (i->admin && !OPEN_FILE(i)) i->admin = 0, chat_admin_over(i->key);
    show(-1, t, i);
    if (i->file > 1) chat_changed(); /* the tray icon shows it */
    i->port = 0; /* said once */
}
static struct item *item_of(struct talk *t, const uint8_t key[8])
{
    struct item *i = t->first;
    while (i && memcmp(i->key, key, 8)) i = i->next;
    return i;
}
static struct item *add(struct talk *t, const uint8_t key[8], int mine, int state, const char *text)
{
    size_t n = strlen(text) + 1;
    /* the oldest ones make room, but not a file that is still on its way */
    for (struct item **p = &t->first; *p && (t->count >= KEEP || t->bytes + n > KEEP_BYTES);) {
        struct item *o = *p;
        if (OPEN_FILE(o)) {
            p = &o->next;
            continue;
        }
        *p = o->next, t->count--, t->bytes -= strlen(o->text) + 1;
        item_free(o);
    }
    for (t->last = t->first; t->last && t->last->next;) t->last = t->last->next;
    struct item *i = calloc(1, sizeof *i + n);
    if (!i) return 0;
    memcpy(i->key, key, 8), memcpy(i->text, text, n);
    i->mine = (uint8_t)mine, i->state = (uint8_t)state, i->at = chat_clock(), i->client = -1;
    if (t->last) t->last->next = i;
    else t->first = i;
    t->last = i, t->count++, t->bytes += n;
    return i;
}

/* ------------------------------------------------------------- going out */
static void push_out(struct talk *t)
{
    struct out *o = t->q;
    if (o && now >= o->again) chat_send(t->id, o->b, (size_t)o->len), o->tries++, o->again = now + (o->tries < 3 ? 250 : o->tries < 6 ? 500 : 900);
}
static int post(struct talk *t, const uint8_t *key, char type, const void *a, size_t an, const void *b, size_t bn)
{
    struct out *o = malloc(sizeof *o + 10 + an + bn), **p = &t->q;
    if (!o) return -1;
    *o = (struct out){.len = (int)(10 + an + bn)};
    o->b[0] = 'C', o->b[9] = (uint8_t)type;
    if (key) memcpy(o->b + 1, key, 8);
    else chat_random(o->b + 1, 8);
    memcpy(o->b + 10, a, an);
    if (bn) memcpy(o->b + 10 + an, b, bn);
    while (*p) p = &(*p)->next;
    *p = o;
    if (o == t->q) push_out(t);
    return 0;
}
static void close_file(struct talk *t, struct item *i, int state)
{
    char why = state == REFUSED ? 'r' : state == LOST ? 'n' : 'c';
    set(t, i, state);
    post(t, 0, 'X', i->key, 8, &why, 1);
}
static void delivered(struct talk *t, int ok)
{
    struct out *o = t->q;
    struct item *i = item_of(t, o->b + 1);
    t->q = o->next;
    if (i && i->mine && !i->file && i->state == SENDING) set(t, i, ok ? SENT : LOST);
    if (i && i->mine && i->file && i->state == WAIT && !ok) set(t, i, FAILED);
    free(o);
    push_out(t);
}
static const char *share_name(uint8_t w)
{
    static const char *const names[] = {"screen", "window", "screen sound", "window sound"};
    return names[w & 3];
}
const char *chat_command(int client, const char *what, const uint8_t id[4], const char *name, char *arg)
{
    struct talk *t = talk_of(id, name);
    const char *s = arg;
    uint8_t key[8];
    now = chat_mono();
    if (!t) return "memory";
    if (!strcmp(what, "say")) {
        char *w = arg;
        for (char *r = arg; *r; r++) *w++ = *r == '\\' && r[1] ? *++r == 'n' ? '\n' : *r : *r;
        *w = 0;
        text_clean(arg, CHAT_TEXT, 1);
        if (!arg[strspn(arg, " \n")]) return "empty";
        chat_random(key, 8);
        struct item *i = add(t, key, 1, SENDING, arg);
        if (!i || post(t, key, 'T', arg, strlen(arg), 0, 0)) return "memory";
        show(-1, t, i);
        return 0;
    }
    if (of_hex(&s, key, 8)) return "command";
    struct item *i = item_of(t, key);
    if (!strcmp(what, "offer")) {
        char *e, nm[CHAT_NAME + 1];
        uint8_t z[8];
        unsigned long long size = strtoull(s, &e, 10);
        if (i || e == s || *e != ' ' || !e[1]) return "command";
        snprintf(nm, sizeof nm, "%s", e + 1), file_clean(nm, CHAT_NAME);
        for (int k = 0; k < 8; k++) z[k] = (uint8_t)(size >> (56 - 8 * k));
        if (!(i = add(t, key, 1, WAIT, nm))) return "memory";
        i->file = 1, i->size = size, i->client = client;
        if (post(t, key, 'O', z, 8, nm, strlen(nm))) return "memory";
        show(-1, t, i);
        return 0;
    }
    if (!strcmp(what, "share")) { /* one at a time; what it shows is only told as a kind, never the name of a window */
        uint8_t w = (uint8_t)(*s >= '0' && *s <= '3' && !s[1] ? *s - '0' : 255);
        if (i || w == 255) return "command";
        for (struct item *k = t->first; k; k = k->next) if (k->file == 2 && k->mine && OPEN_FILE(k)) return "busy";
        if (!(i = add(t, key, 1, WAIT, share_name(w)))) return "memory";
        i->file = 2, i->client = client;
        if (post(t, key, 'S', &w, 1, 0, 0)) return "memory";
        show(-1, t, i);
        return 0;
    }
    if (!strcmp(what, "control")) { /* the friend answers with a port, as for a file */
        uint8_t wish = *s == '1';
        if (i || s[wish]) return "command";
        for (struct item *k = t->first; k; k = k->next) if (k->file == 3 && k->mine && OPEN_FILE(k)) return "busy";
        if (!(i = add(t, key, 1, WAIT, "0"))) return "memory";
        i->file = 3, i->client = client, i->asked = now, i->wish = wish;
        if (post(t, key, 'R', &wish, 1, 0, 0)) return "memory";
        show(-1, t, i);
        return 0;
    }
    if (!i || !i->file) return "gone";
    if (!strcmp(what, "take")) {
        uint8_t m[26];
        char *e;
        long port = strtol(s, &e, 10);
        if (i->mine || i->state != WAIT) return "gone";
        s = e + (*e == ' ');
        if (port < 1 || port > 65535 || of_hex(&s, m + 10, 16)) return "command";
        if (chat_door(id, (uint16_t)port)) return "firewall";
        memcpy(m, key, 8), m[8] = (uint8_t)(port >> 8), m[9] = (uint8_t)port;
        i->client = client;
        set(t, i, GOING);
        return post(t, 0, 'A', m, 26, 0, 0) ? "memory" : 0;
    }
    if (!strcmp(what, "drop")) {
        if (OPEN_FILE(i)) close_file(t, i, !i->mine && i->state == WAIT ? REFUSED : CANCELLED);
        return 0;
    }
    if (!strcmp(what, "path")) {
        if (i->file != 1 || !chat_path(&i->path, s)) return "command";
        show(-1, t, i);
        return 0;
    }
    if (!strcmp(what, "filed")) {
        if (i->state == GOING && *s == '1') set(t, i, DONE);
        else if (i->state == GOING) close_file(t, i, FAILED);
        return 0;
    }
    return "command";
}

/* -------------------------------------------------------------- coming in */
static void tell(struct talk *t)
{
    char l[320], id[9], s[121];
    if (!t->untold || !t->last || now < t->told) return;
    hex_of(id, t->id, 4);
    snprintf(s, sizeof s, "%s", t->last->text), text_clean(s, sizeof s - 1, 1); /* never half a letter */
    for (char *c = s; *c; c++) if (*c == '\n') *c = ' ';
    /* "serve" is not for the person to answer: with no window open, the tray icon starts one for it */
    snprintf(l, sizeof l, "%s %s\t%s\t%s\n", t->last->file == 3 ? *s == '0' ? "remote" : "serve" : t->last->file == 2 ? "screen" : t->last->file ? "file" : "msg", id, t->name, s);
    chat_notice(l);
    t->untold = 0, t->told = now + 1000;
}
static void arrived(struct talk *t, struct item *i)
{
    if (!i) return;
    show(-1, t, i);
    if (i->file == 3 && *i->text != '0') { /* the person said yes to it long ago */
        t->told = 0, t->untold = 1;
        tell(t);
        return;
    }
    for (int k = 0; k < CHAT_CLIENTS; k++) if (reading[k].on && !memcmp(reading[k].id, t->id, 4)) return;
    if (i->file == 1) chat_notice("files\n"); /* wake the receiver even when notices are grouped */
    t->unread++, t->untold = 1;
    chat_changed();
    tell(t);
}
void chat_in(const uint8_t id[4], const char *name, const uint8_t *b, int n)
{
    if (n < 9) return;
    now = chat_mono();
    struct talk *t = talk_of(id, b[0] == 'C' ? name : 0);
    if (!t) return;
    if (b[0] == 'c') {
        if (n == 9 && t->q && !memcmp(t->q->b + 1, b + 1, 8)) delivered(t, 1);
        return;
    }
    if (n < 11 || n > 10 + CHAT_TEXT) return;
    const uint8_t *d = b + 10;
    int dn = n - 10, again = 0;
    for (int k = 0; k < 8; k++) if (!memcmp(t->seen[k], b + 1, 8)) again = 1;
    if (!again) {
        /* a program gone wild on the other side does not fill the memory here */
        t->budget += (double)(now - t->budget_at) / 50, t->budget_at = now;
        if (t->budget > 50) t->budget = 50;
        if (t->budget < 1) return;
        t->budget--;
        memcpy(t->seen[t->nseen++ & 7], b + 1, 8);
    }
    uint8_t ack[9] = {'c'};
    memcpy(ack + 1, b + 1, 8);
    chat_send(id, ack, 9);
    if (again) return;
    char s[CHAT_TEXT + 1];
    if (b[9] == 'T') {
        if (item_of(t, b + 1)) return;
        memcpy(s, d, (size_t)dn), s[dn] = 0, text_clean(s, CHAT_TEXT, 1);
        if (s[strspn(s, " \n")]) arrived(t, add(t, b + 1, 0, SENT, s));
    } else if (b[9] == 'O' && dn > 8 && dn <= 8 + CHAT_NAME) {
        int waiting = 0;
        for (struct item *i = t->first; i; i = i->next) waiting += !i->mine && i->file && i->state == WAIT;
        if (item_of(t, b + 1) || waiting >= OFFERS) return;
        memcpy(s, d + 8, (size_t)dn - 8), s[dn - 8] = 0, file_clean(s, CHAT_NAME);
        struct item *i = add(t, b + 1, 0, WAIT, s);
        if (i) i->file = 1;
        for (int k = 0; i && k < 8; k++) i->size = i->size << 8 | d[k];
        arrived(t, i);
    } else if (b[9] == 'S') { /* a later version may say more than one byte */
        if (item_of(t, b + 1)) return;
        for (struct item *i = t->first; i; i = i->next) if (i->file == 2 && !i->mine && i->state == WAIT) set(t, i, CANCELLED); /* a new one takes the place of the last */
        struct item *i = add(t, b + 1, 0, WAIT, share_name(d[0]));
        if (i) i->file = 2;
        arrived(t, i);
    } else if (b[9] == 'R') {
        if (item_of(t, b + 1)) return;
        for (struct item *i = t->first; i; i = i->next) if (i->file == 3 && !i->mine && i->state == WAIT) set(t, i, CANCELLED);
        /* whoever comes in without a question only gets what was allowed for good: for more the person is asked */
        int keeps = chat_keeps(id), wish = d[0] & 1 && keeps >= 0;
        char may[2] = {(char)('0' + (wish && !keeps ? 0 : chat_trust(id) & CAN_ALL)), 0};
        struct item *i = add(t, b + 1, 0, WAIT, may);
        if (!i) return;
        i->file = 3, i->asked = now, i->wish = (uint8_t)wish, i->admin = *may != '0' && keeps > 0;
        if (*may != '0' && !chat_people()) close_file(t, i, LOST);
        else arrived(t, i);
    } else if (b[9] == 'A' && dn == 26) {
        struct item *i = item_of(t, d);
        if (!i || !i->mine || i->state != WAIT) return;
        i->port = (uint16_t)(d[8] << 8 | d[9]), memcpy(i->token, d + 10, 16);
        set(t, i, GOING);
    } else if (b[9] == 'X' && dn == 9) {
        struct item *i = item_of(t, d);
        if (i && OPEN_FILE(i)) set(t, i, d[8] == 'r' && i->mine ? REFUSED : d[8] == 'n' && i->mine ? LOST : CANCELLED);
    }
}

/* ------------------------------------------------------------- the rest */
void chat_reading(int client, const uint8_t *id)
{
    if (client < 0 || client >= CHAT_CLIENTS) return;
    reading[client].on = !!id;
    if (!id) return;
    memcpy(reading[client].id, id, 4);
    struct talk *t = talk_of(id, 0);
    if (t && t->unread) t->unread = t->untold = 0, chat_changed();
}
void chat_all(int client)
{
    for (struct talk *t = talks; t; t = t->next) for (struct item *i = t->first; i; i = i->next) show(client, t, i);
}
void chat_client_gone(int client)
{
    chat_reading(client, 0);
    for (struct talk *t = talks; t; t = t->next)
        for (struct item *i = t->first; i; i = i->next) if (OPEN_FILE(i) && i->client == client) close_file(t, i, CANCELLED);
}
void chat_left(const uint8_t id[4])
{
    struct talk *t = talk_of(id, 0);
    if (!t) return;
    now = chat_mono();
    while (t->q) delivered(t, 0);
    for (struct item *i = t->first; i; i = i->next) if (OPEN_FILE(i)) set(t, i, FAILED);
}
void chat_forget(const uint8_t id[4])
{
    for (struct talk **p = &talks; *p; p = &(*p)->next) if (!memcmp((*p)->id, id, 4)) {
        struct talk *t = *p;
        *p = t->next;
        for (struct item *i = t->first, *n; i; i = n) n = i->next, item_free(i);
        for (struct out *o = t->q, *n; o; o = n) n = o->next, free(o);
        free(t);
        return;
    }
}
int chat_unread(const uint8_t id[4])
{
    struct talk *t = talk_of(id, 0);
    return t ? t->unread : 0;
}
int chat_showing(void)
{
    for (struct talk *t = talks; t; t = t->next)
        for (struct item *i = t->first; i; i = i->next) if (i->file == 2 && i->mine && i->state == GOING) return 1;
    return 0;
}
int chat_controlled(void)
{
    for (struct talk *t = talks; t; t = t->next)
        for (struct item *i = t->first; i; i = i->next) if (i->file == 3 && !i->mine && i->state == GOING) return 1;
    return 0;
}
static struct item *used(const uint8_t id[4], const uint8_t key[8], struct talk **t) /* this PC, by that friend, or asked for */
{
    *t = talk_of(id, 0);
    struct item *i = *t ? item_of(*t, key) : 0;
    return i && i->file == 3 && !i->mine && OPEN_FILE(i) ? i : 0;
}
const char *chat_admin(const uint8_t id[4], const uint8_t key[8], int on)
{
    struct talk *t;
    struct item *i = used(id, key, &t);
    if (!i) return "gone";
    if (i->admin == on) return 0;
    i->admin = (uint8_t)on;
    if (!on) chat_admin_over(key);
    show(-1, t, i);
    return 0;
}
int chat_admin_now(int client, const uint8_t id[4], const uint8_t key[8])
{
    struct talk *t;
    struct item *i = used(id, key, &t);
    return i && i->admin && i->state == GOING && i->client == client;
}
void chat_let_go(void)
{
    now = chat_mono();
    for (struct talk *t = talks; t; t = t->next)
        for (struct item *i = t->first; i; i = i->next) if (i->file == 3 && !i->mine && i->state == GOING) close_file(t, i, CANCELLED);
}
int64_t chat_tick(int64_t t0)
{
    int64_t next = t0 + 3600000;
    now = t0;
    for (struct talk *t = talks; t; t = t->next) {
        int busy = !!t->q;
        for (struct item *i = t->first; i && !busy; i = i->next) busy = OPEN_FILE(i);
        if (t->untold) {
            tell(t);
            if (t->untold && t->told < next) next = t->told;
        }
        if (!busy) {
            t->down = 0;
            continue;
        }
        if (!chat_send(t->id, 0, 0)) t->down = 0;
        else if (!t->down) t->down = now;
        else if (now - t->down > 60000) {
            chat_left(t->id), t->down = 0;
            continue;
        }
        /* the person of the other side is not there: nobody comes in an hour later because of an old question */
        for (struct item *i = t->first; i; i = i->next) if (i->file == 3 && i->state == WAIT && now - i->asked >= ASK_CONTROL + (i->mine ? 0 : 5000)) {
            if (i->mine) close_file(t, i, CANCELLED);
            else set(t, i, CANCELLED);
        }
        if (t->q && now >= t->q->again) {
            if (t->q->tries >= TRIES) delivered(t, 0);
            else push_out(t);
        }
        int64_t w = t->q ? t->q->again : now + 5000;
        if (w < next) next = w;
    }
    return next;
}
