/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The pass of a version: 32 bytes that only the packages of the project carry,
 * new ones for each version. packaging/build.sh writes them here in its own
 * copy, so they are not in the repository, and this file stays as it is.
 *
 * Two copies of Elo connect only with the same pass. That is what keeps apart
 * the versions of before and the copies that somebody changed: a friend is
 * another program on this PC's network, and has to be the one that both think
 * it is. What is built from here has no pass, and connects to other copies that
 * have none. Whoever wants a circle of their own builds with a pass of their own:
 *   make CFLAGS="-DELO_PASS=0x12,0x34,..."   32 numbers, the same for everybody */
#ifndef ELO_PASS
#define ELO_PASS 0
#endif
