/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The chat of the service against a friend with a hostile program, and against
 * a window that says nonsense. Built with the sanitizers:
 * cc -g -fsanitize=address,undefined -o build/fuzz_chat tests/fuzz_chat.c src/chat.c src/code.c vendor/monocypher.c */
#include "../src/chat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int64_t t = 1000;
static int bad, lines, sent, up = 1;
static uint8_t last[1100];
static int last_n;
static void line(const char *l)
{
    size_t n = strlen(l);
    int quote = 0;
    lines++;
    if (!n || l[n - 1] != '\n' || strchr(l, '\n') != l + n - 1) bad++, printf("FAIL line: %s\n", l);
    for (const char *c = l; *c; c++) if (*c == '\\') c++; else quote += *c == '"';
    if (quote & 1) bad++, printf("FAIL quotes: %s\n", l);
}
int chat_send(const uint8_t id[4], const void *b, size_t n) { (void)id; if (!up) return -1; if (n) memcpy(last, b, n), last_n = (int)n, sent++; return 0; }
int chat_door(const uint8_t id[4], uint16_t port) { (void)id; return !port; }
static void keep(char *to, size_t n, const char *l) { snprintf(to, n, "%s", l); }
static char said[1200], told[500];
void chat_tell(int client, const char *l) { (void)client; line(l), keep(said, sizeof said, l); }
void chat_notice(const char *l) { keep(told, sizeof told, l); if (strchr(l, '\n') != l + strlen(l) - 1 || strlen(l) > 400) bad++, printf("FAIL notice: %s\n", l); }
void chat_random(void *p, size_t n) { for (uint8_t *b = p; n--;) *b++ = (uint8_t)rand(); }
void rnd(void *p, size_t n) { chat_random(p, n); } /* for code.c */
int64_t chat_mono(void) { return t; }
int64_t chat_clock(void) { return t; }
void chat_changed(void) {}
static int trust, people = 1, keeps = -1, over;
int chat_trust(const uint8_t id[4]) { return id[0] == 1 ? trust : 0; }
int chat_people(void) { return people; }
int chat_keeps(const uint8_t id[4]) { return id[0] == 1 ? keeps : 0; }
void chat_admin_over(const uint8_t key[8]) { (void)key, over++; }
/* a request to use this PC, by hand: who waits, who comes in, and when it is too late */
static void one(uint8_t who, char type, const uint8_t key[8], const void *d, int n)
{
    uint8_t b[64] = {'C', who, 9, (uint8_t)type};
    static uint8_t serial;
    chat_random(b + 1, 8);
    if (key) memcpy(b + 1, key, 8);
    b[8] = key ? b[8] : ++serial, b[9] = (uint8_t)type;
    memcpy(b + 10, d, (size_t)n);
    chat_in((uint8_t[4]){who}, "Ana", b, 10 + n);
}
static int expect(const char *what, int ok) { if (!ok) bad++, printf("FAIL %s: %s", what, said); return ok; }
static void by_hand(void)
{
    static const uint8_t k[6][8] = {{1}, {2}, {3}, {4}, {5}, {6}};
    char arg[80];
    one(0, 'R', k[0], "", 1);
    expect("a request waits", strstr(said, "\"state\":\"wait\"") && strstr(said, "\"remote\":\"0\"") && !chat_controlled() && !strncmp(told, "remote ", 7));
    one(0, 'R', k[1], "\7\7\7", 3); /* what a friend writes does not say what it may */
    expect("nor by its own word", !!strstr(said, "\"remote\":\"0\""));
    strcpy(arg, "0200000000000000 7001 abababababababababababababababab");
    expect("a yes", !chat_command(0, "take", (uint8_t[4]){0}, "Ana", arg) && strstr(said, "going") && chat_controlled());
    chat_let_go();
    expect("and enough", strstr(said, "cancelled") && !chat_controlled());
    trust = 5, *told = 0;
    one(1, 'R', k[2], "", 1);
    expect("trusted: served without a question", strstr(said, "\"remote\":\"5\"") && !strncmp(told, "serve ", 6) && !chat_unread((uint8_t[4]){1}));
    one(2, 'R', k[3], "", 1);
    expect("another one is not", !!strstr(said, "\"remote\":\"0\""));
    people = 0;
    one(1, 'R', k[4], "", 1);
    expect("nobody is there: said at once", strstr(said, "\"state\":\"lost\"") && sent && last_n == 19 && last[18] == 'n');
    people = 1;
    strcpy(arg, "0600000000000000");
    expect("mine", !chat_command(0, "control", (uint8_t[4]){2}, "Ana", arg) && strstr(said, "\"mine\":true") && strstr(said, "wait"));
    strcpy(arg, "0700000000000000");
    const char *e = chat_command(0, "control", (uint8_t[4]){2}, "Ana", arg);
    expect("one at a time", e && !strcmp(e, "busy"));
    for (int i = 0; i < 90; i++) if (last_n > 8 && last[0] == 'C') last[0] = 'c', chat_in((uint8_t[4]){2}, "Ana", last, 9);
    t += ASK_CONTROL - 10, chat_tick(t);
    expect("still waits", !strstr(said, "cancelled"));
    t += 10, chat_tick(t);
    expect("not for ever", !!strstr(said, "cancelled"));
    uint8_t no[9] = {8};
    strcpy(arg, "0800000000000000"), chat_command(0, "control", (uint8_t[4]){2}, "Ana", arg);
    no[8] = 'n', one(2, 'X', 0, no, 9);
    expect("nobody at the other side", !!strstr(said, "\"state\":\"lost\""));
    /* also as administrator: on Windows, and with a yes of its own */
    static const uint8_t a[5][8] = {{0x11}, {0x12}, {0x13}, {0x14}, {0x15}}, me[4] = {1};
    trust = 5, keeps = -1, one(1, 'R', a[0], "\1", 1);
    expect("on Linux there is nothing to ask for", strstr(said, "\"remote\":\"5\"") && !strstr(said, "wish") && !strstr(said, "admin"));
    keeps = 0, one(1, 'R', a[1], "", 1);
    expect("without a question only what was allowed", strstr(said, "\"remote\":\"5\"") && !strstr(said, "admin"));
    *told = 0, t += 2000, one(1, 'R', a[2], "\1", 1);
    expect("for more the person is asked", strstr(said, "\"remote\":\"0\"") && strstr(said, "\"wish\":true") && !strstr(said, "admin") && !strncmp(told, "remote ", 7));
    over = 0;
    expect("not this one", !strcmp(chat_admin(me, a[4], 1), "gone") && !strcmp(chat_admin((uint8_t[4]){2}, a[2], 1), "gone"));
    expect("a yes for that", !chat_admin(me, a[2], 1) && strstr(said, "\"admin\":true") && !chat_admin_now(3, me, a[2]));
    strcpy(arg, "1300000000000000 7001 abababababababababababababababab");
    expect("now, and only for the window that lets the friend in", !chat_command(3, "take", me, "Ana", arg) && chat_admin_now(3, me, a[2]) && !chat_admin_now(4, me, a[2]) && !over);
    expect("not any more", !chat_admin(me, a[2], 0) && !strstr(said, "admin") && over == 1 && !chat_admin_now(3, me, a[2]) && chat_controlled());
    chat_admin(me, a[2], 1), chat_let_go();
    expect("and it ends with the use", over == 2 && !chat_admin_now(3, me, a[2]) && !strcmp(chat_admin(me, a[2], 1), "gone"));
    keeps = 1, one(1, 'R', a[3], "\1", 1);
    expect("allowed for good", strstr(said, "\"remote\":\"5\"") && strstr(said, "\"admin\":true"));
    strcpy(arg, "1500000000000000 2"), e = chat_command(0, "control", (uint8_t[4]){3}, "Ana", arg);
    expect("nonsense", e && !strcmp(e, "command"));
    strcpy(arg, "1500000000000000 1");
    expect("asked by me", !chat_command(0, "control", (uint8_t[4]){3}, "Ana", arg) && strstr(said, "\"wish\":true") && last_n == 11 && last[9] == 'R' && last[10] == 1);
    for (uint8_t i = 0; i < 4; i++) chat_forget((uint8_t[4]){i});
}
int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 400000;
    static const char *const what[] = {"say", "offer", "share", "take", "drop", "filed", "path", "x", "control"};
    static const char kinds[] = "TOSAXZR";
    srand(7);
    by_hand();
    for (long k = 0; k < rounds; k++) {
        uint8_t id[4] = {(uint8_t)(rand() % 3)}, b[1300];
        int n = rand() % 8 ? rand() % 60 : rand() % 1300;
        t += rand() % 200, up = rand() % 50 > 0;
        chat_random(b, (size_t)n);
        if (rand() % 3) for (int i = 10; i < n; i++) b[i] = (uint8_t)"aé\n\"\\/.: 😄"[rand() % 15];
        if (rand() % 20) b[0] = rand() % 4 ? 'C' : 'c';
        if (n > 9) b[9] = (uint8_t)kinds[rand() % 7], memset(b + 1, rand() % 40, 8);
        if (n > 18 && rand() % 2) memset(b + 10, rand() % 40, 8);
        if (n > 26 && b[9] == 'A') n = 36;
        if (n > 19 && b[9] == 'X') n = 19;
        uint8_t *exact = malloc((size_t)n + !n); /* so that one byte too far is seen */
        memcpy(exact, b, (size_t)n), chat_in(id, "Zé\"\\", exact, n), free(exact);
        if (last_n > 8 && rand() % 2) last[0] = 'c', chat_in(id, "Zé", last, 9);
        char arg[4096], key[17];
        for (int i = 0, v = rand() % 40; i < 8; i++) snprintf(key + 2 * i, 3, "%02x", v);
        switch (rand() % 8) {
        case 6: snprintf(arg, sizeof arg, "%s /ho\"me\\é/%.*d.mp4", key, rand() % 1100, 7); break;
        case 5: snprintf(arg, sizeof arg, "%s %d", key, rand() % 5); break;
        case 0: snprintf(arg, sizeof arg, "%s %d ../a/b\\\"%c.zip", key, rand(), rand() % 26 + 'a'); break;
        case 1: snprintf(arg, sizeof arg, "%s %d abababababababababababababababab", key, rand() % 70000); break;
        case 2: snprintf(arg, sizeof arg, "%s 1", key); break;
        case 3: memset(arg, "\\n a"[rand() % 4], 3000), arg[3000 - rand() % 2999] = 0; break;
        case 4: for (int i = 0; i < 40; i++) arg[i] = (char)(rand() % 255 + 1); arg[40] = 0; break;
        default: *arg = 0;
        }
        chat_command(rand() % 8, what[rand() % 9], id, "Zé", arg);
        if (!(rand() % 50)) trust = rand() % 9, people = rand() % 5 > 0, keeps = rand() % 3 - 1;
        if (!(rand() % 3)) { /* the numbers of these are all alike, see above */
            uint8_t one_[8];
            memset(one_, rand() % 40, 8);
            if (rand() % 2) chat_admin(id, one_, rand() % 2);
            if (chat_admin_now(rand() % 8, id, one_) && !chat_controlled()) bad++;
        }
        if (!(rand() % 200)) chat_let_go();
        if (chat_controlled() > 1) bad++;
        if (!(rand() % 9)) chat_tick(t);
        if (!(rand() % 60)) chat_reading(rand() % 9, rand() % 2 ? id : 0);
        if (!(rand() % 400)) chat_all(rand() % 8);
        if (!(rand() % 90)) chat_client_gone(rand() % 8);
        if (!(rand() % 300)) chat_left(id);
        if (!(rand() % 5000)) chat_forget(id);
        if (chat_unread(id) < 0) bad++;
    }
    for (uint8_t i = 0; i < 3; i++) chat_forget((uint8_t[4]){i});
    printf("%s fuzz chat: %ld rounds, %d lines, %d packets\n", bad ? "FAIL" : "PASS", rounds, lines, sent);
    return !!bad;
}
