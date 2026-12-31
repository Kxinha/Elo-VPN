/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* chat.h: messages and files between two friends, the part of the service.
 *
 * Everything travels inside the tunnel, so the friend is known by its key and
 * nobody else reads it. The service delivers the messages and remembers them
 * while Elo is open; nothing is ever written to the disk. Of a file it only
 * carries the offer and the answer: the content goes from one window to the
 * other over TCP, and only after the other side accepted it.
 *
 *   'C' key[8] type data    needs an answer, comes again until it gets one
 *        'T' text
 *        'O' size[8] name          a file is offered; its key is the key above
 *        'S' what                  the screen is offered in the same way (since 0.10.0)
 *        'R' how                   asks to use the PC of the friend (since 0.25.0); how 1: also as
 *                                  administrator (since 0.27.0, the ones before do not look at it)
 *        'A' offer[8] port[2] token[16]   accepted: call this port, say this
 *        'X' offer[8] 'r' or 'c'   refused, cancelled; 'n' nobody is there to serve it
 *   'c' key[8]              the answer
 */
#ifndef ELO_CHAT_H
#define ELO_CHAT_H
#include <stddef.h>
#include <stdint.h>

#define CHAT_TEXT 1000   /* bytes of one message */
#define CHAT_NAME 200    /* of the name of a file */
#define CHAT_PATH 1024   /* of where it is on this PC */
#define CHAT_CLIENTS 8
enum { SHARE_WINDOW = 1, SHARE_SOUND = 2 }; /* WHAT: one window and not the whole screen; with sound */
enum { CAN_MOUSE = 1, CAN_KEYS = 2, CAN_PAD = 4, CAN_ALL = 7 }; /* what a friend may use of this PC */
#define ASK_CONTROL 120000 /* ms that a request to use the PC of a friend waits for an answer */

/* from the tunnel: n bytes that start with 'C' or 'c' */
void chat_in(const uint8_t id[4], const char *name, const uint8_t *b, int n);
/* say TEXT | offer KEY SIZE NAME | share KEY WHAT | control KEY [1] | take KEY PORT TOKEN | drop KEY | filed KEY 0|1 |
 * path KEY WHERE (the file is there on this PC: for a window that opens later, never told to the friend);
 * returns what is wrong, or 0 */
const char *chat_command(int client, const char *what, const uint8_t id[4], const char *name, char *arg);
void chat_reading(int client, const uint8_t *id);  /* what is in front of the person; 0 nothing */
void chat_all(int client);                         /* everything so far, for a new window */
void chat_client_gone(int client);
void chat_left(const uint8_t id[4]);               /* the friend closed Elo */
void chat_forget(const uint8_t id[4]);
int chat_unread(const uint8_t id[4]);
void chat_quote(char *to, size_t cap, int *n, const char *s); /* s as the inside of a JSON text, after the n bytes that are there */
int chat_path(char **at, const char *s);           /* keeps the place of a file; 0 when it is not one */
int chat_showing(void);                            /* a friend is watching the screen of this PC */
int chat_controlled(void);                         /* a friend is using this PC */
/* That friend, who asks with this key or is in already, may also use what belongs to the administrator here, or not any
 * more; returns what is wrong, or 0. And whether it is so now, for this window which serves it. Only on Windows */
const char *chat_admin(const uint8_t id[4], const uint8_t key[8], int on);
int chat_admin_now(int client, const uint8_t id[4], const uint8_t key[8]);
void chat_let_go(void);                            /* and not any more */
int64_t chat_tick(int64_t now);                    /* when to call it again */

/* what elod.c does for it */
int chat_send(const uint8_t id[4], const void *b, size_t n);  /* -1 when not connected */
int chat_door(const uint8_t id[4], uint16_t port);            /* this friend may call this TCP port, for a moment */
int chat_trust(const uint8_t id[4]);                          /* what this friend may use without a question: MOUSE | KEYS | PAD */
int chat_keeps(const uint8_t id[4]);                          /* also as administrator: 1 without a question, 0 with one, -1 this PC cannot */
void chat_admin_over(const uint8_t key[8]);                   /* the use with this key ended, or may not go on so */
int chat_people(void);                                        /* whether there is a window or a tray icon to serve somebody */
void chat_tell(int client, const char *line);                 /* to one window, or to all of them (-1) */
void chat_notice(const char *line);                           /* to the tray icon */
void chat_random(void *p, size_t n);
int64_t chat_mono(void);                                      /* ms, only forwards */
int64_t chat_clock(void);                                     /* ms since 1970 */
void chat_changed(void);                                      /* the state has news */

#endif
