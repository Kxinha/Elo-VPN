/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Whoever sits at this PC, as "elod owner" notices them on Linux: t_owner ELOD.
 * The mouse, the keyboards and the others are made with uinput and look like
 * real ones, so this wants root, in a virtual machine: tests/root.sh runs it.
 */
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <linux/vt.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int bad, wire = -1;
static pid_t service;
static char place[64];
static void ok(const char *what, int yes, const char *more) { printf("%s owner: %s  %s\n", yes ? "PASS" : "FAIL", what, more), fflush(stdout), bad += !yes; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static void rest(int n) { usleep((useconds_t)n * 1000); }

/* ------------------------------------------------- what is under the hands */
static void put(int fd, int type, int code, int v)
{
    struct input_event e = {.type = (uint16_t)type, .code = (uint16_t)code, .value = v};
    if (write(fd, &e, sizeof e) < 0) perror("write");
}
static void say(int fd, int type, int code, int v) { put(fd, type, code, v), put(fd, EV_SYN, SYN_REPORT, 0); }
static void key(int fd, int code, int v) { say(fd, EV_KEY, code, v); }
static void tap(int fd, int code) { key(fd, code, 1), rest(30), key(fd, code, 0), rest(30); }
/* keys, rel: what it has, with a 0 at the end, where REL_X is written as 100. axes: ABS_X and ABS_Y, or those of fingers, from 0 to this */
static int make(const char *name, const char *phys, int vendor, int prop, const int *keys, const int *rel, int axes, int most)
{
    int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    struct uinput_setup s = {.id = {.bustype = BUS_USB, .vendor = (uint16_t)vendor, .product = 1}};
    if (fd < 0) return -1;
    if (keys) ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (; keys && *keys; keys++) ioctl(fd, UI_SET_KEYBIT, *keys);
    if (rel) ioctl(fd, UI_SET_EVBIT, EV_REL);
    for (; rel && *rel; rel++) ioctl(fd, UI_SET_RELBIT, *rel % 100);
    for (int i = 0; most && i < 2; i++) {
        struct uinput_abs_setup a = {.code = (uint16_t)(axes + i), .absinfo = {.maximum = most, .value = most / 2}};
        ioctl(fd, UI_SET_EVBIT, EV_ABS), ioctl(fd, UI_ABS_SETUP, &a);
    }
    if (phys) ioctl(fd, UI_SET_PHYS, phys);
    if (prop) ioctl(fd, UI_SET_PROPBIT, prop);
    snprintf(s.name, sizeof s.name, "%s", name);
    ioctl(fd, UI_DEV_SETUP, &s);
    if (!ioctl(fd, UI_DEV_CREATE)) return fd;
    return close(fd), -1;
}
static const int board[] = {KEY_ESC, KEY_Q, KEY_A, KEY_SPACE, KEY_F3, KEY_LEFTCTRL, KEY_LEFTALT, KEY_LEFTSHIFT, KEY_LEFTMETA, 0}, mouse[] = {BTN_LEFT, BTN_RIGHT, 0}, moves[] = {100 + REL_X, REL_Y, REL_WHEEL, 0},
                 finger[] = {BTN_TOUCH, BTN_TOOL_FINGER, 0}, pad[] = {BTN_SOUTH, BTN_EAST, 0}, joystick[] = {BTN_TRIGGER, BTN_THUMB, 0};
static int a_board(const char *name) { return make(name, "usb/a", 0x1b1c, 0, board, 0, 0, 0); }
static int a_mouse(const char *name, int vendor) { return make(name, "usb/b", vendor, 0, mouse, moves, 0, 0); }

/* -------------------------------------------------------- what the service says */
static int looks_at(void) /* how many devices it has open */
{
    char p[64], f[400], to[256];
    int n = 0;
    snprintf(p, sizeof p, "/proc/%d/fd", service);
    DIR *d = opendir(p);
    for (struct dirent *e; d && (e = readdir(d));) {
        snprintf(f, sizeof f, "%s/%s", p, e->d_name);
        ssize_t k = readlink(f, to, sizeof to - 1);
        if (k > 0) to[k] = 0, n += !strncmp(to, "/dev/input/", 11);
    }
    if (d) closedir(d);
    return n;
}
static double used(void) /* ms of the processor */
{
    char p[64], b[600];
    unsigned long u = 0, k = 0;
    snprintf(p, sizeof p, "/proc/%d/stat", service);
    FILE *f = fopen(p, "re");
    if (f && fgets(b, sizeof b, f)) sscanf(strrchr(b, ')') + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &u, &k);
    if (f) fclose(f);
    return (double)(u + k) * 1000 / (double)sysconf(_SC_CLK_TCK);
}
static struct { int touched, alarms, other; double first, last; char all[4000]; } heard;
static void listen_for(int time) /* all of it for so long */
{
    const double t0 = ms();
    memset(&heard, 0, sizeof heard), heard.first = heard.last = -1;
    for (double left; (left = t0 + time - ms()) > 0;) {
        struct pollfd p = {wire, POLLIN, 0};
        char b[64];
        if (poll(&p, 1, (int)left + 1) <= 0) continue;
        ssize_t n = read(wire, b, sizeof b);
        if (n <= 0) { heard.other += 1000; return; }
        for (ssize_t i = 0; i < n; i++) {
            size_t l = strlen(heard.all);
            if (l < sizeof heard.all - 1) heard.all[l] = b[i];
            if (b[i] == 't') heard.last = ms() - t0, heard.first = heard.first < 0 ? heard.last : heard.first, heard.touched++;
            else if (b[i] == '!') heard.alarms++;
            else heard.other++;
        }
    }
}
static void quiet(void) { do listen_for(250); while (heard.touched || heard.alarms); }
static const char *told(void) { static char b[200]; snprintf(b, sizeof b, "%d letters, %d alarms, the first after %.1f ms, the last after %.0f", heard.touched, heard.alarms, heard.first, heard.last); return b; }
static int call(void)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    strcpy(a.sun_path, place);
    for (int i = 0; i < 100; i++, rest(20)) if (!connect(fd, (void *)&a, sizeof a)) return fd;
    return close(fd), -1;
}
/* what happens while somebody listens */
static void meanwhile(int time, void (*f)(int), int fd)
{
    pid_t p = fork();
    if (!p) { rest(20), f(fd); _exit(0); }
    listen_for(time), waitpid(p, 0, 0);
}
static void moved(int fd) { for (int i = 0; i < 10; i++) say(fd, EV_REL, REL_X, 4), rest(4); }
static void shakes(int fd) { for (int i = 0; i < 100; i++) say(fd, EV_REL, i & 1 ? REL_X : REL_Y, i & 2 ? 1 : -1), rest(8); }
static void turned(int fd) { say(fd, EV_REL, REL_WHEEL, -1); }
static void typed(int fd) { tap(fd, KEY_A); }
static void held(int fd) { key(fd, KEY_A, 1), rest(1500), key(fd, KEY_A, 0); }
static void dragged(int fd) { key(fd, BTN_LEFT, 1), rest(1500), key(fd, BTN_LEFT, 0); }
static void f3(int fd) { tap(fd, KEY_F3); }
static void with(int fd, int first, int second) { key(fd, first, 1), second ? key(fd, second, 1) : (void)0, rest(30), tap(fd, KEY_F3), second ? key(fd, second, 0) : (void)0, key(fd, first, 0); }
static void ctrl_f3(int fd) { with(fd, KEY_LEFTCTRL, 0); }
static void ctrl_alt_f3(int fd) { with(fd, KEY_LEFTCTRL, KEY_LEFTALT); }
static void ctrl_shift_f3(int fd) { with(fd, KEY_LEFTCTRL, KEY_LEFTSHIFT); }
static void ctrl_meta_f3(int fd) { with(fd, KEY_LEFTMETA, KEY_LEFTCTRL); }
static void at_once(int fd) { put(fd, EV_KEY, KEY_LEFTCTRL, 1), put(fd, EV_KEY, KEY_F3, 1), put(fd, EV_SYN, SYN_REPORT, 0), put(fd, EV_KEY, KEY_F3, 0), put(fd, EV_KEY, KEY_LEFTCTRL, 0), put(fd, EV_SYN, SYN_REPORT, 0); }
static void a_little(int fd) { for (int i = 0; i < 20; i++) say(fd, EV_ABS, ABS_X, 16384 + i % 2 * 40), rest(10); }
static void far_away(int fd) { say(fd, EV_ABS, ABS_X, 20000); }
static void fingers(int fd) { put(fd, EV_KEY, BTN_TOUCH, 1), say(fd, EV_ABS, ABS_MT_POSITION_X, 900), rest(40), key(fd, BTN_TOUCH, 0); }
static void pressed(int fd) { tap(fd, BTN_SOUTH), tap(fd, BTN_TRIGGER), say(fd, EV_ABS, ABS_X, 10), rest(20), say(fd, EV_ABS, ABS_X, 200); }
static void flood(int fd) { for (double t = ms(), n = 0; n < 16000; n++) { say(fd, EV_REL, REL_X, 3); while (ms() < t + n / 8) {} } } /* 8000 times a second */

int main(int argc, char **argv)
{
    if (argc < 2) return fputs("usage: t_owner ELOD\n", stderr), 2;
    snprintf(place, sizeof place, "/tmp/t_owner.%d", getpid());
    int m = a_mouse("a mouse", 0x1d57), k = a_board("a keyboard"), stuck = a_board("one with a key that is always down");
    if (m < 0 || k < 0 || stuck < 0) return ok("this needs /dev/uinput", 0, ""), 1;
    key(stuck, KEY_ESC, 1), rest(400);
    if (!(service = fork())) { execl(argv[1], argv[1], "owner", "--sock", place, (char *)0); _exit(127); }
    int one = call(), before = looks_at();
    close(one), rest(300);
    ok("nothing is looked at while nobody asks", before >= 0 && one >= 0 && !looks_at(), "");
    wire = call(), listen_for(300);
    char t[200];
    struct vt_stat console = {0};
    const int seen = looks_at(), tty = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (tty >= 0) ioctl(tty, VT_GETSTATE, &console);
    snprintf(t, sizeof t, "%d devices, it says \"%.20s\"", seen, heard.all);
    ok("it looks once somebody asks, and a key that was down before is nobody", wire >= 0 && seen >= 3 && !strcmp(heard.all, "r"), t);

    meanwhile(400, moved, m), ok("the mouse", heard.touched && heard.touched < 5 && !heard.alarms && heard.first < 70, told()), quiet();
    meanwhile(1000, shakes, m), ok("a desk that shakes is nobody", !heard.touched, told()), quiet();
    meanwhile(300, turned, m), ok("the wheel", heard.touched == 1 && heard.first < 45, told()), quiet();
    meanwhile(400, typed, k), ok("a key, and only that something was touched", heard.touched && !heard.alarms && !heard.other && strspn(heard.all, "t") == strlen(heard.all) && heard.first < 45, told()), quiet();
    meanwhile(2100, held, k), ok("a key that is held goes on counting, and no longer", heard.touched >= 4 && heard.last > 1450 && heard.last < 1700, told()), quiet();
    meanwhile(2100, dragged, m), ok("and so does a button", heard.touched >= 4 && heard.last > 1450 && heard.last < 1700, told()), quiet();
    meanwhile(400, f3, k), ok("F3 alone is only a key", heard.touched && !heard.alarms, told()), quiet();
    meanwhile(400, ctrl_f3, k), ok("Ctrl and F3: out", heard.alarms == 1, told()), quiet();
    meanwhile(400, ctrl_alt_f3, k), ok("not with Alt, which goes to a console", heard.touched && !heard.alarms, told()), quiet();
    meanwhile(400, ctrl_shift_f3, k), ok("nor with Shift", heard.touched && !heard.alarms, told()), quiet();
    meanwhile(400, ctrl_meta_f3, k), ok("nor with the key of the system", heard.touched && !heard.alarms, told()), quiet();
    meanwhile(300, at_once, k), ok("a keyboard that presses them at once", heard.alarms == 1, told()), quiet();
    int other = a_board("a second keyboard");
    listen_for(2400), quiet(), key(k, KEY_LEFTCTRL, 1);
    meanwhile(400, f3, other), ok("one that was plugged in meanwhile, and Ctrl on the first", heard.alarms == 1, told()), key(k, KEY_LEFTCTRL, 0), quiet();
    close(other), rest(100);
    meanwhile(300, typed, k), ok("unplugged, and the others go on", heard.touched && looks_at() == seen, told()), quiet();

    int odd = make("a keyboard that also has the buttons of a controller", "usb/g", 0x1b1c, 0, (const int[]){BTN_LEFT, BTN_SOUTH, BTN_TRIGGER, KEY_VOLUMEUP, 0}, moves, 0, 0);
    listen_for(2400), quiet();
    meanwhile(300, turned, odd), ok("a keyboard that says it has the buttons of a controller", heard.touched == 1, told()), quiet(), close(odd), rest(100);
    int tablet = make("the mouse of a virtual machine", "usb/c", 0x0627, 0, mouse, 0, ABS_X, 32767), touch = make("a touchpad", "i2c", 0x06cb, INPUT_PROP_POINTER, finger, 0, ABS_MT_POSITION_X, 1200), his = make("Microsoft X-Box 360 pad", "elo/friend", 0x045e, 0, pad, 0, ABS_X, 255),
        mine = make("a controller", "usb/d", 0x045e, 0, pad, 0, ABS_X, 255), stick = make("a joystick", "usb/e", 0x046d, 0, joystick, 0, ABS_X, 255), tilt = make("a sensor", "usb/f", 0x054c, INPUT_PROP_ACCELEROMETER, pad, 0, ABS_X, 255), steam = a_mouse("made by Steam", 0x28de);
    listen_for(2400), quiet(), snprintf(t, sizeof t, "%d devices more of 7", looks_at() - seen);
    ok("no controllers, no sensors and nothing of Steam", looks_at() == seen + 2 && tablet >= 0 && touch >= 0 && his >= 0 && mine >= 0 && stick >= 0 && tilt >= 0 && steam >= 0, t);
    meanwhile(400, a_little, tablet), ok("one that says where it is, and hardly moves", !heard.touched, told()), quiet();
    meanwhile(300, far_away, tablet), ok("and moves", heard.touched && heard.first < 45, told()), quiet();
    meanwhile(300, fingers, touch), ok("a finger on a touchpad", heard.touched && heard.first < 45, told()), quiet();
    meanwhile(400, pressed, his), ok("the controller of the friend is not somebody here", !heard.touched, told()), quiet();
    meanwhile(400, moved, steam), ok("nor is what Steam makes of it", !heard.touched, told()), quiet();
    for (int i = 0, all[] = {tablet, touch, his, mine, stick, tilt, steam}; i < 7; i++) close(all[i]);

    /* a program that gives the keys other places takes the keyboard for itself */
    int maps = a_board("made by a program"), from = -1;
    for (int i = 0; i < 64 && from < 0; i++) {
        char p[40], n[80] = "";
        snprintf(p, sizeof p, "/dev/input/event%d", i), from = open(p, O_RDONLY | O_CLOEXEC);
        if (from >= 0 && (ioctl(from, EVIOCGNAME(79), n) < 0 || strcmp(n, "a keyboard"))) close(from), from = -1;
    }
    listen_for(2400), quiet();
    const int took = from >= 0 && !ioctl(from, EVIOCGRAB, 1);
    meanwhile(300, typed, k), ok("a keyboard that another program took says nothing by itself", took && !heard.touched, told()), quiet();
    meanwhile(400, ctrl_f3, maps), ok("and what that program makes of it counts", heard.touched && heard.alarms == 1, told()), quiet();
    close(from), close(maps), rest(100), quiet();

    double c = used(), s = ms();
    meanwhile(2200, flood, m), c = used() - c, s = ms() - s, snprintf(t, sizeof t, "%s, %.0f ms of the processor in %.0f", told(), c, s);
    ok("a mouse that speaks 8000 times a second costs nothing", heard.touched >= 15 && heard.touched <= 23 && c < s * .05, t), quiet();
    close(wire), rest(400);
    ok("nobody asks any more, and nothing is looked at", !looks_at() && !kill(service, 0), "");
    kill(service, SIGKILL), waitpid(service, 0, 0), unlink(place);
    if (console.v_active) ioctl(tty, VT_ACTIVATE, console.v_active);
    return !!bad;
}
