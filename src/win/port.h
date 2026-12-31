/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* port.h: what the C programs of Elo ask of the system, on Windows.
 *
 * elod.c and helper.c are written for Linux. Here are the same names over
 * Winsock and Win32: sockets that say in errno what went wrong, epoll, files
 * with UTF-8 names. Below that, the parts that Windows does in its own way. */
#ifndef ELO_PORT_H
#define ELO_PORT_H
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

/* ---- sockets */
typedef uint32_t in_addr_t;
#define SOCK_CLOEXEC 0x10000 /* no socket is ever inherited */
#define SOCK_NONBLOCK 0x20000
#define MSG_DONTWAIT 0       /* the sockets that use it never wait */
#define MSG_NOSIGNAL 0
#undef SO_REUSEPORT          /* here SO_REUSEADDR is enough for that */
int x_socket(int family, int type, int proto);
int x_bind(int s, const void *a, socklen_t n);
int x_connect(int s, const void *a, socklen_t n);
int x_listen(int s, int n);
int x_accept4(int s, void *a, socklen_t *n, int flags);
int x_getsockname(int s, void *a, socklen_t *n);
int x_getpeername(int s, void *a, socklen_t *n);
int x_setsockopt(int s, int level, int name, const void *v, socklen_t n);
int x_getsockopt(int s, int level, int name, void *v, socklen_t *n);
ssize_t x_send(int s, const void *b, size_t n, int flags);
ssize_t x_sendto(int s, const void *b, size_t n, int flags, const void *a, socklen_t an);
ssize_t x_recv(int s, void *b, size_t n, int flags);
ssize_t x_recvfrom(int s, void *b, size_t n, int flags, void *a, socklen_t *an);
int x_poll(struct pollfd *f, unsigned n, int ms);
int x_close(int s);
#define socket x_socket
#define bind x_bind
#define connect x_connect
#define listen x_listen
#define accept4 x_accept4
#define getsockname x_getsockname
#define getpeername x_getpeername
#define setsockopt x_setsockopt
#define getsockopt x_getsockopt
#define send x_send
#define sendto x_sendto
#define recv x_recv
#define recvfrom x_recvfrom
#define poll x_poll
#define close x_close        /* for sockets; files are closed with fclose() */

/* ---- epoll, one list for the whole program */
enum { EPOLLIN = 1, EPOLLOUT = 4, EPOLLERR = 8, EPOLLHUP = 16 };
enum { EPOLL_CTL_ADD, EPOLL_CTL_DEL, EPOLL_CTL_MOD };
struct epoll_event { uint32_t events; union { uint64_t u64; } data; };
int epoll_ctl(int ep, int op, int s, struct epoll_event *e);
int epoll_wait(int ep, struct epoll_event *e, int max, int ms);
/* what comes from elsewhere than a socket, told by other threads */
enum { T_RAW4 = 1, T_RAW6, T_LISTEN, T_NL, T_SIG, T_HELPER, T_CTL, T_CLIENT, T_ALT, T_TLISTEN, T_TCP, T_RELAY, T_TUNNEL };
void post(int type, unsigned a);

/* ---- files */
FILE *x_fopen(const char *path, const char *mode);
int x_rename(const char *from, const char *to); /* replaces, as on Linux */
wchar_t *wide(const char *s);                   /* free() it */
char *utf8(const wchar_t *s);
#define fopen x_fopen
#define rename x_rename
#define fsync _commit
#define usleep(us) Sleep(((us) + 999) / 1000)
int x_gethostname(char *b, size_t n);
#define gethostname x_gethostname
char *x_strcasestr(const char *s, const char *what);
#define strcasestr x_strcasestr
ssize_t x_getline(char **l, size_t *cap, FILE *f);
#define getline x_getline
#define explicit_bzero(p, n) SecureZeroMemory(p, n)
void alarm(unsigned seconds);

/* the functions of nl.c return -errno; here also -(SYS_ERROR + an error of Windows) */
#define SYS_ERROR 0x100000
const char *sys_error(int r);

/* ---- the service (service.c) */
int port_start(void);                           /* 0 = ready */
int elo_main(int argc, char **argv);            /* main() of elod.c */
void win_log(const char *b, int n);
void win_note(const char *what, DWORD e);       /* what did not work, and the error of Windows */
const char *win_dir(void);                      /* where the program is, UTF-8, with the last bar */
/* the programs of the person: at most 8, numbered from 0 */
int pipe_open(const char *name);
int pipe_accept(void);                          /* the number of the next one, or -1 */
int pipe_read(int c, void *b, size_t n);        /* like recv() */
int pipe_send(int c, const void *b, size_t n);
void pipe_close(int c);
unsigned long pipe_program(int c);              /* the process at the other end, 0 when it is gone */
int pipe_admin(int c);                          /* whether that one runs as administrator */
/* the other end, for the command line */
int srv_open(const char *name);
int srv_send(const char *b);
int srv_recv(char *b, size_t n, int ms);        /* 0 = it closed, -1 = nothing in that time (ms < 0: waits for ever) */
void srv_show(const char *b, size_t n);
/* the child process that talks with the router */
int helper_spawn(uint16_t port, const char *stun, const char *job);
void helper_wait(int ms);
int helper_read(void *b, size_t n);
void helper_kill(void);

/* ---- the network (net.c) */
int watch_network(void);                        /* tells T_NL 0 when an address changes, T_NL 1 when the card is gone */
int route_to(int v6, void *gateway, uint32_t *ifindex); /* 0 = there is one, by a real card */
#endif
