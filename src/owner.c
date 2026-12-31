/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Whoever sits at this PC comes before a friend who uses it from far away. For
 * that the window of Elo has to hear that somebody touched the mouse or the
 * keyboard, and Wayland shows those only to the window in front. This is the
 * part that may look at them: "elod owner", a process of its own, with a user
 * that can read them and has no network, no files and no other permission (see
 * data/elo-owner.service). It looks only while a friend is there, and all that
 * it ever says is one of these letters, ten times a second at most:
 *
 *   r   it looks               n   there is nothing here that it may look at
 *   t   something was touched, and never what
 *   !   Ctrl and F3 together: out with the friend
 */
#include "elo.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

enum { DEVS = 64, CLIENTS = 8, NUMBERS = 1024, BITS = 8 * sizeof(long),
       EVERY = 100,     /* ms between two letters */
       REST = 20,       /* ms without looking after something came: a mouse for games says it 8000 times a second */
       HELD = 60000 };  /* ms that a key which stays down counts: one that is stuck, or a book on the keyboard, is nobody */
#define WORDS(n) ((n) / BITS + 1)
static struct dev {
    int fd, number;                             /* of /dev/input/event */
    unsigned long down[WORDS(KEY_CNT)];         /* the keys and the buttons that are held */
    unsigned long pressed[WORDS(KEY_CNT)];      /* those of them that went down while this looked: one that always is says nothing */
    int64_t key_at, from;                       /* when one of them changed; since when these movements are added up */
    int64_t dx, dy;
    int last[4];                                /* the place on a touchpad or a screen that counted last */
} devs[DEVS];
static const uint16_t places[4] = {ABS_X, ABS_Y, ABS_MT_POSITION_X, ABS_MT_POSITION_Y};
static struct { int fd; uid_t uid; } clients[CLIENTS];
static struct timespec passed[NUMBERS];         /* devices that are none of these, and when they came */
static int64_t now, told;
static int any_user, looks, came, went, waits;  /* came, went: somebody who listens. waits: something more was touched, and it is told when it is time for the next letter */

static int64_t clock_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int has(const unsigned long *b, int n) { return b[(unsigned)n / BITS] >> ((unsigned)n % BITS) & 1; }
static void leave(int i) { close(clients[i].fd), clients[i].fd = -1, went = 1; }
static void tell(char c)
{
    for (int i = 0; i < CLIENTS; i++) if (clients[i].fd >= 0 && send(clients[i].fd, &c, 1, MSG_DONTWAIT | MSG_NOSIGNAL) < 0 && errno != EAGAIN) leave(i);
}
static void touched(void)
{
    if (now - told < EVERY) { waits = 1; return; }
    told = now, waits = 0, tell('t');
}
static int held(int a, int b)
{
    for (int i = 0; i < DEVS; i++) if (devs[i].fd >= 0 && (has(devs[i].down, a) || has(devs[i].down, b))) return 1;
    return 0;
}

/* ------------------------------------------------------------ the devices */
/* Steam makes a mouse and controllers that do what one in the hand tells them,
 * and that may be the controller of the friend */
static int made_by_steam(int fd, int n)
{
    struct input_id id = {0};
    char p[64], to[256];
    snprintf(p, sizeof p, "/sys/class/input/event%d", n);
    ssize_t k = ioctl(fd, EVIOCGID, &id) < 0 || id.vendor != 0x28de ? 0 : readlink(p, to, sizeof to - 1);
    if (k <= 0) return 0;
    to[k] = 0;
    return !!strstr(to, "/virtual/");
}
/* What a person at this PC has under the hands. Not a lid, a plug or a sensor;
 * and not a controller, which the window reads by itself: the one that a friend
 * brought is among them. A program that gives the keys other places has taken
 * the keyboard for itself, and what it makes of it is the one that counts. */
static int wanted(int fd, int n)
{
    unsigned long kinds[WORDS(EV_CNT)] = {0}, keys[WORDS(KEY_CNT)] = {0}, moves[WORDS(REL_CNT)] = {0}, axes[WORDS(ABS_CNT)] = {0}, props[WORDS(INPUT_PROP_CNT)] = {0};
    char phys[64] = "";
    if (ioctl(fd, EVIOCGBIT(0, sizeof kinds), kinds) < 0 || (!has(kinds, EV_KEY) && !has(kinds, EV_REL))) return 0;
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys), ioctl(fd, EVIOCGBIT(EV_REL, sizeof moves), moves), ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes);
    ioctl(fd, EVIOCGPROP(sizeof props), props), ioctl(fd, EVIOCGPHYS(sizeof phys - 1), phys);
    if (has(props, INPUT_PROP_ACCELEROMETER) || !strcmp(phys, "elo/friend")) return 0; /* see Mine in hands_linux.cpp */
    /* some keyboards and mice say that they have the buttons of a controller too, but none has its sticks */
    int stick = (has(keys, BTN_SOUTH) || has(keys, BTN_TRIGGER)) && has(axes, ABS_X) && !has(moves, REL_X) && !(has(keys, KEY_Q) && has(keys, KEY_SPACE));
    return !stick && !made_by_steam(fd, n);
}
static void search(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        struct dev *room = 0;
        struct stat s;
        int mine = 0, n = strncmp(e->d_name, "event", 5) || !isdigit((unsigned char)e->d_name[5]) ? -1 : atoi(e->d_name + 5);
        if (n < 0 || n >= NUMBERS || fstatat(dirfd(d), e->d_name, &s, 0) || !S_ISCHR(s.st_mode)) continue;
        for (int i = 0; i < DEVS; i++) if (devs[i].fd < 0) room = room ? room : &devs[i]; else if (devs[i].number == n) mine = 1;
        if (mine || !room || (passed[n].tv_sec == s.st_ctim.tv_sec && passed[n].tv_nsec == s.st_ctim.tv_nsec)) continue;
        int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue; /* another time: the permission may come a moment later */
        if (!wanted(fd, n)) { passed[n] = s.st_ctim, close(fd); continue; }
        *room = (struct dev){.fd = fd, .number = n};
        ioctl(fd, EVIOCGKEY(sizeof room->down), room->down);
        for (int k = 0; k < 4; k++) { struct input_absinfo a = {0}; if (!ioctl(fd, EVIOCGABS(places[k]), &a)) room->last[k] = a.value; }
    }
    if (d) closedir(d);
}
static void forget(struct dev *d) { close(d->fd), *d = (struct dev){.fd = -1}; }

static void happened(struct dev *d, const struct input_event *e)
{
    if (e->type == EV_SYN && e->code == SYN_DROPPED) { /* more came than there was room for */
        ioctl(d->fd, EVIOCGKEY(sizeof d->down), d->down), touched();
        for (unsigned k = 0; k < WORDS(KEY_CNT); k++) d->pressed[k] &= d->down[k];
    } else if (e->type == EV_KEY && e->code < KEY_CNT && e->code != KEY_RESERVED && e->code != KEY_UNKNOWN) { /* these two are no keys: something that a device tells its maker */
        const unsigned k = e->code / BITS;
        const unsigned long bit = 1ul << e->code % BITS;
        if (e->value) d->down[k] |= bit, d->pressed[k] |= bit;
        else d->down[k] &= ~bit, d->pressed[k] &= ~bit;
        d->key_at = now;
        if (e->code == KEY_F3 && e->value == 1 && held(KEY_LEFTCTRL, KEY_RIGHTCTRL) && !held(KEY_LEFTALT, KEY_RIGHTALT) && !held(KEY_LEFTSHIFT, KEY_RIGHTSHIFT) && !held(KEY_LEFTMETA, KEY_RIGHTMETA)) tell('!');
        touched();
    } else if (e->type == EV_REL && (e->code == REL_X || e->code == REL_Y)) {
        /* a desk that shakes moves a mouse too, a hair to one side and back */
        if (now - d->from > 200) d->from = now, d->dx = d->dy = 0;
        *(e->code == REL_X ? &d->dx : &d->dy) += e->value;
        if (llabs(d->dx) + llabs(d->dy) >= 10) d->from = 0, touched();
    } else if (e->type == EV_REL && e->code != REL_MISC) { /* the wheel */
        touched();
    } else if (e->type == EV_ABS) {
        for (int k = 0; k < 4; k++) if (e->code == places[k]) {
            struct input_absinfo a = {0};
            int64_t by = llabs((int64_t)e->value - d->last[k]);
            if (by && !ioctl(d->fd, EVIOCGABS(places[k]), &a) && by * 1000 > ((int64_t)a.maximum - a.minimum) * 3) d->last[k] = e->value, touched();
        }
    }
}
/* false: it was unplugged */
static int hear(struct dev *d)
{
    struct input_event e[64];
    ssize_t n;
    while ((n = read(d->fd, e, sizeof e)) > 0) for (size_t i = 0; i < (size_t)n / sizeof *e; i++) happened(d, &e[i]);
    return n < 0 && errno == EAGAIN;
}

/* -------------------------------------------------------------- the window */
/* The person at the screen, and root. Somebody else who has a session here
 * does not hear when that person writes. */
static int allowed(uid_t uid)
{
    char p[64], l[128];
    int ok = 0;
    if (any_user || uid == 0 || uid == getuid()) return 1;
    snprintf(p, sizeof p, "/run/systemd/users/%u", uid);
    FILE *f = fopen(p, "re");
    while (f && fgets(l, sizeof l, f)) if (!strcmp(l, "STATE=active\n")) ok = 1;
    if (f) fclose(f);
    return ok;
}
static void come_in(int door)
{
    int fd = accept4(door, 0, 0, SOCK_CLOEXEC | SOCK_NONBLOCK), i = 0;
    struct ucred u;
    socklen_t n = sizeof u;
    if (fd < 0) return;
    while (i < CLIENTS && clients[i].fd >= 0) i++;
    if (i == CLIENTS || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &u, &n) || !allowed(u.uid)) { close(fd); return; }
    clients[i].fd = fd, clients[i].uid = u.uid, came = 1;
}
static int listen_at(const char *path)
{
    const char *n = getenv("LISTEN_FDS"), *p = getenv("LISTEN_PID");
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (!path && n && p && atoi(p) == getpid() && atoi(n) == 1) return fcntl(3, F_SETFD, FD_CLOEXEC), fcntl(3, F_SETFL, O_NONBLOCK), 3;
    if (!path || strlen(path) >= sizeof a.sun_path) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    strcpy(a.sun_path, path), unlink(path);
    return fd < 0 || bind(fd, (void *)&a, sizeof a) || chmod(path, 0666) || listen(fd, 8) ? -1 : fd;
}
int owner_main(int argc, char **argv)
{
    const char *path = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--any-user")) any_user = 1;
        else if (!strcmp(argv[i], "--sock") && i + 1 < argc) path = argv[++i];
        else return fprintf(stderr, "usage: elod owner [--sock FILE [--any-user]]   started by elo-owner.socket\n"), 2;
    }
    const int door = listen_at(path);
    if (door < 0) return fprintf(stderr, "elo: owner: %s\n", path ? strerror(errno) : "elo-owner.socket starts this one"), 1;
    for (int i = 0; i < DEVS; i++) devs[i].fd = -1;
    for (int i = 0; i < CLIENTS; i++) clients[i].fd = -1;
    now = clock_ms(), told = now - EVERY;
    int64_t next = now, quiet = now + 5000;
    while (1) {
        int people = 0, down = 0, seen = 0, wait = 5000;
        now = clock_ms(), went = 0;
        if (now >= next || came) {
            for (int i = 0; i < CLIENTS; i++) if (clients[i].fd >= 0) { if (allowed(clients[i].uid)) people++; else leave(i); } /* the PC may be of somebody else by now */
            if (people) search();
            next = now + 2000;
        } else for (int i = 0; i < CLIENTS; i++) people += clients[i].fd >= 0;
        if (people) quiet = now + 5000;
        else if (!path && now >= quiet) return 0; /* the next one that calls starts it again */
        for (int i = 0; i < DEVS; i++) if (devs[i].fd >= 0) {
            if (!people) { forget(&devs[i]); continue; } /* nobody asks, and nothing is looked at */
            seen++;
            for (unsigned k = 0; k < WORDS(KEY_CNT) && now - devs[i].key_at < HELD; k++) if (devs[i].pressed[k]) down = 1;
        }
        if (people && (came || !!seen != looks)) looks = !!seen, tell(looks ? 'r' : 'n');
        came = 0;
        if (down) touched();
        if (waits && now - told >= EVERY) touched();

        struct pollfd p[1 + CLIENTS + DEVS] = {{door, POLLIN, 0}};
        for (int i = 0; i < CLIENTS; i++) p[1 + i] = (struct pollfd){clients[i].fd, POLLIN, 0}; /* -1 is left out */
        for (int i = 0; i < DEVS; i++) p[1 + CLIENTS + i] = (struct pollfd){devs[i].fd, POLLIN, 0};
        if (people && next - now < wait) wait = (int)(next - now);
        if (down && wait > 400) wait = 400;
        if (waits && told + EVERY - now < wait) wait = (int)(told + EVERY - now);
        if (poll(p, sizeof p / sizeof *p, wait < 0 || went ? 0 : wait) <= 0) continue;
        now = clock_ms();
        for (int i = 0; i < CLIENTS; i++) if (p[1 + i].revents) { /* nothing is asked of this one: it only goes away */
            char b[64];
            ssize_t n = recv(clients[i].fd, b, sizeof b, MSG_DONTWAIT);
            if (!n || (n < 0 && errno != EAGAIN)) leave(i);
        }
        int some = 0;
        for (int i = 0; i < DEVS; i++) if (p[1 + CLIENTS + i].revents) some = 1, hear(&devs[i]) ? (void)0 : forget(&devs[i]);
        if (p[0].revents) come_in(door);
        if (some) poll(0, 0, REST);
    }
}
