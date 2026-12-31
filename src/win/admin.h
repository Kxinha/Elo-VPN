/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* admin.h: what the window of Elo and the helper of admin.c say to each other,
 * over two pipes that nobody else has. Both are programs of the same installer. */
#ifndef ELO_ADMIN_H
#define ELO_ADMIN_H
#include <windows.h>
#include <stdint.h>

/* The orders, as SendInput has them. flags: those of a mouse; with ADMIN_KEY
 * those of a key, and then x is its name in Windows and y its scan code. */
#define ADMIN_KEY 0x80000000u
struct admin_order { uint32_t flags; int32_t x, y; uint32_t data; };

/* The news. ADMIN_TOUCHED: whoever sits there uses the PC; a: 1 for the key that
 * throws the friend out. ADMIN_DESK: what is in front, a: DESK_ONE of these.
 * ADMIN_POINTER: x, y, flags and handle of the pointer, while Windows asks.
 * ADMIN_PICTURE: left, top, right and bottom of the screen with the question,
 * the first row that changed and how many; the rows follow, 4 bytes for each
 * point. The first one of each question is whole. */
enum { ADMIN_TOUCHED = 1, ADMIN_DESK, ADMIN_POINTER, ADMIN_PICTURE };
enum { DESK_OPEN, DESK_ASKS, DESK_SHUT }; /* the usual one; Windows asks for a permission; the lock screen and the like, where nobody comes in */
struct admin_news { uint32_t kind; int32_t a[7]; };

/* ---- the service, which starts it (admin.c) */
int admin_start(DWORD window, char *to, size_t cap); /* for this process of the window: writes the numbers of its two pipes there. 0, or -1 */
void admin_stop(void);
int admin_runs(void);
int admin_main(void);                                /* the helper itself */
#endif
