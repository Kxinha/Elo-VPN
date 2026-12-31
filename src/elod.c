/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* elod: the Elo service.
 *
 * It creates the virtual network and finds a direct path to each friend. On
 * Linux the traffic itself never comes through here: the kernel encrypts it
 * (WireGuard) and carries it (VXLAN), so once friends are connected this
 * program sleeps. The kernel of Windows has neither: there tunnel.c does the
 * same work in this process (USER_NET), and the files in win/ stand for the
 * parts of the system that are different.
 *
 * How two PCs find each other without a server in the middle:
 *   1. each one learns its own addresses: local, IPv6, and the public IPv4
 *      and port as seen by a STUN server; the router is also asked to open
 *      the port (PCP, NAT-PMP, UPnP);
 *   2. the new member shows a code, a key that lasts until Elo closes. The
 *      owner of the network makes an invitation with those addresses that only
 *      this key opens. The request to get in arrives by itself, or as a reply
 *      code. The other members get the addresses through the tunnels that
 *      already exist, so nobody has to send codes to everybody;
 *   3. both send small signed probes to every address of the other at the
 *      same time, from the very port WireGuard uses. That opens the way in
 *      both routers.
 * The best way comes first and has a moment for itself; when nobody answers,
 * the next one joins in: the local network, the local network through the
 * router (see "gates"), IPv6, the IKE port on IPv6, the public IPv4, many ports
 * against guesses when one NAT keeps changing ports, and TCP when UDP is
 * blocked. A friend that both are connected to helps them meet: it tells one
 * that the other is looking for it, see "the meeting point". When nothing
 * opens, and only then, a friend who agreed to lend its Internet can carry the
 * packets: see "the bridge".
 */
#include "os.h"
#include "elo.h"
#include "chat.h"
#include "pass.h"
#include "update_key.h"
#ifdef _WIN32
#include "win/admin.h"
#endif
#include "../vendor/monocypher-ed25519.h"
#include "../vendor/monocypher.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifndef _WIN32
#include <linux/filter.h>
#include <linux/rtnetlink.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/random.h>
#include <sys/signalfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#endif
#ifdef USER_NET
#include "tunnel.h"
#endif

#define MAX_PEERS 512
#define MAX_NETS 64
#define MAX_MEMBERS 255 /* one byte in the list */
#define MAX_ASK 6
#define ROSTER_MAX (39 + NAME_MAX_LEN + 32 * MAX_MEMBERS + 64)
#define MAX_CAND 14
#define MAX_CLIENTS 8
#define MAX_TRUST 64
#define MAX_TCP 12
#define NALT 256
#define MAGIC 0xE10E10A1u
#define COOKIE 0x2112A442u
#define PROBE_LEN 76  /* this form stays: it is how a version learns that a friend has another one, see apart() */
#define PROBE_OLD 56  /* the one of before 0.28.0 */
#define APART 90000   /* how long a friend with another Elo is known to be there after its last probe */
#define KEEPALIVE 25
#define PROOF 3000 /* how long a connection has to show that it goes on after an address of this PC changed */
#define BRIDGE_HALF 1200 /* what one message of the bridge carries */
#ifndef FRESH
#define FRESH 600000 /* how long a side that just lost a friend, or got another address, keeps its many ports open: see window() */
#define SLOW 250     /* and how often the other one guesses two of them, for as long as it takes: twice this time, or once for each friend that is away */
#endif

#ifndef CLOSES
#define CLOSES 900000 /* a newer version came out while friends are connected: how long the network still stays open */
#define LOOKS 86400000 /* how often the newest version is asked for */
#endif

enum { S_SEARCH, S_TRY, S_UP };
#ifndef _WIN32
enum { T_RAW4 = 1, T_RAW6, T_LISTEN, T_NL, T_SIG, T_HELPER, T_CTL, T_CLIENT, T_ALT, T_TLISTEN, T_TCP, T_RELAY, T_TUNNEL };
#endif
enum { V_RAW, V_ALT, V_TCP, V_BRIDGE, V_MEET };

/* A prediction and a random guess can reach the same address as an ordinary
 * probe. The friend echoes the transaction ID even on older versions. */
enum { K_PREDICT = K_SEEN + 1, K_GUESS, K_ROAM, K_GATE, K_TCP, K_ANSWER, K_OWN };
/* The direct ways in the order of their turns, as the window hears of the ones that were tried. */
static const struct { int kind; const char *name; } ways[] = {{K_LAN, "lan"}, {K_GATE, "router"}, {K_V6, "ipv6"}, {K_V6IKE, "ipv6-500"},
    {K_V4, "punch"}, {K_MAPPED, "mapped"}, {K_PREDICT, "predict"}, {K_GUESS, "ports"}, {K_TCP, "tcp"}};
struct cand { uint8_t kind, answered; struct ep e, outside; int64_t ok, bad; };
/* Only the window ever decodes an image file. The service and friends see
 * one fixed size of pixels, in pieces small enough for a tunnel packet. */
enum { PHOTO_PART = 1152, PHOTO_PARTS = PHOTO_BYTES / PHOTO_PART, PHOTO_ALL = (1u << PHOTO_PARTS) - 1 };
_Static_assert(PHOTO_PARTS < 32 && PHOTO_PART * PHOTO_PARTS == PHOTO_BYTES, "photo packet size");
struct photo {
    uint8_t id[16], rgb[PHOTO_BYTES];
    char hex[33];
};
static struct photo *mine_photo;
struct half { uint16_t seq; uint8_t have, pad; uint16_t n[2]; uint8_t b[2][BRIDGE_HALF]; };
struct peer {
    int used, state, nc, cur_kind, ms, bye, over_tcp;
    struct card card;
    uint8_t id[4], kp[32], kw[32], mac[6], txid[8], predict_id[8], guess_id[8]; /* kp: which friend it is; kw: and that it has the same Elo */
    int apart;           /* it is there, and with another Elo: A_OLD, A_NEW or A_OTHER */
    int64_t apart_at;
    uint32_t ip, under;
    char ver[16];        /* the Elo of the friend, as it says; empty before 0.5.0 */
    int in6;             /* and whether it has the IPv6 address of the network */
    int chat, lists;     /* and whether it has the chat, and tells what it has (0.7.0) */
    int voice, screen;   /* calls (0.9.0), and the screen (0.10.0) */
    int remote, lets, admin; /* its PC can be used from far away, if its person says yes (0.25.0); or said so already, for this one; also as administrator (0.27.0) */
    int group;           /* the chat and the calls of a network (0.12.0), and what it does there: see group.h */
    int seat_flags, seat_what, voice_n;
    uint8_t seat_net[8], seat_call[8], seat_key[8], seat_told[8], watch_token[16];
    int64_t seat_until, seat_tell, voice_at, group_at;
    double group_budget;
    uint8_t last_call[8];
    int64_t last_call_until, ring_at;
    int admitted, photos; /* at least one shared network, photo support */
    struct photo *photo;
    uint32_t missing, sending;
    int attempts;
    int64_t request_at, send_at;
    struct cand cand[MAX_CAND];
    struct ep cur, outside; /* our address as seen in the winning reply */
    int64_t burst, since, next_ping, first_ok, set_at, rx_at, up_at, hello_at, ask_at, ask_gap, told_at, next_spray, next_alt, next_tcp, ping_back, kick, w_hs, seen_up; /* seen_up: heard for the last time while connected */
    int news;                /* came online, and nobody was told yet */
    struct ep w_ep;      /* last reading of the tunnel */
    uint64_t rx, tx, rx_set, w_rx, w_tx;
    int w_ok;
    uint16_t alt;        /* hard NAT: the local port that got through */
    struct ep alt_ep;
    int alt_at, list_at;
    int64_t alt_until, ports_until; /* until when it hears of that port again; and until when it may guess the many ports: see many_ports() */
    int relay, tc;       /* TCP mode and bridge: local socket towards WireGuard, connection */
    int carry, bridged;  /* its person agreed to carry packets for others (0.21.0); it understands packets that come that way (0.11.1) */
    int meets, knows, helps; /* it is a meeting point for others; it understands one (0.21.0); it can bring a new member in */
    int met_n;           /* how many times this search asked a meeting point */
    int64_t met, next_meet; /* when both sides last heard from each other over one: they try together from then on */
    int bridge, seen;    /* 1 + place of the friend that carries mine to this one, and of who brought the last */
    int moving, had;     /* changing to a better path; a bridge worked before */
    int64_t next_bridge, quiet, gone_at, carry_at;
    int64_t doubt, asked; /* an address changed: until when this way has to prove itself, and the last question */
    int64_t straight;    /* when a probe came without the router, though this PC was using it */
    int64_t turn, heard; /* when the ways began to have their turns, the best first; the last probe of the friend */
    int64_t begun;       /* since when the list says that it is trying: like since, but a way that answered and did not work does not begin it again */
    unsigned tried;      /* 1 << kind of each direct way tried since one worked, and K_ANSWER when a port did answer */
    int64_t retry_until; /* synchronize the next UDP and TCP attempts after a failed search */
    int64_t hope;        /* until when this side is fresh again, however long the search already takes: see window() */
    uint32_t gate;       /* its address in the network at home, while the packets for it go to the router */
    uint16_t seq;
    struct half *halves;
};
struct tconn { int fd, peer, up, dialed; int64_t born; int inlen, outlen, outat; uint8_t *in, *out; };
struct echo { uint64_t token; int64_t at; long seq; };
struct client {
    int fd, watch, tray, len, necho;
    unsigned told;
    char *in;
    struct echo echo[4];
    int confirming;
    uint8_t net[32], guest[32]; /* identities to check again when the STUN replies arrive */
};
struct door { uint32_t ip; uint16_t port; int64_t until; };
struct stun { struct ep srv, seen; uint8_t txid[12]; int ok; };

/* A network is the public key of its owner. Who belongs to it is a list signed
 * with that key: any member can pass it on, nobody else can change it. */
enum { N_JOIN, N_MEMBER, N_OUT, N_PAUSED }; /* paused: a member, but on this PC the network is off */
struct ask {
    int used, refused, tries;
    struct card card;
    struct ep from;
    uint8_t key[32], tag[32]; /* what its messages are sealed with, and the code it was invited by */
    struct photo *photo;      /* on its way, or whole when nothing is missing */
    uint32_t missing, wanted, gate; /* gate: as for a friend */
    int64_t next, gate_at;
};
struct net {
    int used, state, mine, n, rn, nask, mute; /* mute: no notices of what happens in it */
    uint8_t npub[32], nsec[64], secret[16], owner[32], id[8];
    uint32_t ver;
    char name[NAME_MAX_LEN + 1];
    uint8_t m[MAX_MEMBERS][32], ros[ROSTER_MAX];
    struct ask ask[MAX_ASK];
    int64_t next_ask, since;
    uint8_t tag[32];     /* joining: the code of this PC that the invitation was made for */
    int tagged, heard;   /* it has one (0.13.0); the owner got the request */
    int faces;           /* parts of the photo that may still be sent before getting in */
    uint8_t *part;       /* a long list on its way, in pieces */
    uint32_t part_ver, part_have;
    int part_n, part_len;
};
static struct net nets[MAX_NETS];
static struct peer peers[MAX_PEERS];
static struct card *spare; /* where the members of paused networks were, for when it goes on */
static int nspare;
static struct tconn tcps[MAX_TCP];
static struct client clients[MAX_CLIENTS];
static struct rule rules[MAX_RULES];
static struct door doors[16];
/* Who may use this PC without a question each time. It is said of a key and not
 * of a name or an address, only by the person of this PC, and it ends when that
 * friend is in none of my networks any more. */
static struct trust { uint8_t pub[32]; int can, admin; } trusts[MAX_TRUST]; /* admin: on Windows, also as administrator, which only one of them can allow */
static int ntrust;
static char show_id[9];
static int64_t show_at;
static int nrules, fw_open, door_on = 1, lan_on = 1, meet_on = 1, carry_on, carry_max, want_on = 1, is_on, tell_online = 1, tell_joined = 1; /* tell_*: which notices the person wants */
static uint8_t key[32], pub[32], my_id[4], my_mac[6];
static uint8_t once[32], once_pub[32]; /* the code to be invited: new each time Elo opens, never saved */
static uint32_t my_ip, my_under;
static int in6_on; /* elo0 has its IPv6 address */
static uint16_t port;
static char my_name[NAME_MAX_LEN + 1], state_path[512], sock_path[108], run_error[160];
static const char *stun_arg = "";
static struct card me;
static int have_card;
static int ep, raw4 = -1, raw6 = -1, lsock = -1, helper_fd = -1, ctl = -1, tlisten = -1, tstun = -1;
#ifndef _WIN32
static int nlmon = -1, sigfd = -1;
static pid_t helper_pid;
#endif
static int if_net, if_wg, dirty, card_dirty, stay, no_auth, verbose, quitting;
static const uint8_t pass[32] = {ELO_PASS};
static uint8_t my_ver[3], code_mark[2]; /* code_mark: at the start of each code, to say which Elo made it */
static char must[16];              /* the newer version that is out: this one is over */
static int64_t must_at, look_at;   /* when the network closes because of it; when to ask for the newest one again */
static int looks;                  /* how many times it was asked because of a friend */
#ifndef USER_NET
static int fw_old;                 /* the friends in the rules are not the ones of now */
#endif
static struct stun stuns[4];
static int64_t confirm_until;
static unsigned confirm_wait, confirm_got;
static int nstun, stun_tries, resolved, ready, udp_dead, have4, have6, hard, pin_ok;
static struct ep tcp_srv, local4, local6, was4, was6, mapped; /* was: the ones before the last change */
static char map_how[16], pin_how[16], map_no[10]; /* how the router opened the port, or why it did not */
static int pin_id;
static struct ep tcp_seen;
static int away; /* for how many friends a direct way is being looked for */
static int64_t now, next_stun, next_helper, next_wg, next_push, idle_since, net_check, save_at;
static char helper_buf[512];
static int helper_closing;
static int helper_len;

/* ------------------------------------------------------------- basics */
#ifndef _WIN32
int64_t mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}
int64_t micro(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
int64_t wall(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}
void rnd(void *p, size_t n)
{
    if (getrandom(p, n, 0) != (ssize_t)n) abort();
}
#endif
static void logf_(int lv, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void logf_(int lv, const char *f, ...)
{
    char b[400];
    va_list v;
    if (lv > verbose) return;
    va_start(v, f);
    int n = vsnprintf(b, sizeof b - 1, f, v);
    va_end(v);
    if (n < 0) return;
    if (n > (int)sizeof b - 2) n = (int)sizeof b - 2;
    b[n++] = '\n';
#ifdef _WIN32
    win_log(b, n);
#else
    if (write(2, b, (size_t)n) < 0) return;
#endif
}
#define say(...) logf_(0, __VA_ARGS__)
#define dbg(...) logf_(1, __VA_ARGS__)
/* only the packages of the project have a pass */
static int official(void)
{
    uint8_t any = 0;
    for (int i = 0; i < 32; i++) any |= pass[i];
    return any != 0;
}
static int ver_read(const char *s, uint8_t v[3]) /* 0 = it is one */
{
    unsigned a[3];
    int n = 0;
    if (sscanf(s, "%3u.%3u.%3u%n", &a[0], &a[1], &a[2], &n) != 3 || s[n] || a[0] > 255 || a[1] > 255 || a[2] > 255) return -1;
    for (int i = 0; i < 3; i++) v[i] = (uint8_t)a[i];
    return 0;
}
static void put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24), b[1] = (uint8_t)(v >> 16), b[2] = (uint8_t)(v >> 8), b[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static void watch_fd(int fd, int type, unsigned a, unsigned b)
{
    struct epoll_event e = {.events = EPOLLIN, .data.u64 = (uint64_t)type << 48 | (uint64_t)a << 24 | b};
    epoll_ctl(ep, EPOLL_CTL_ADD, fd, &e);
}
static const char *ip4s(uint32_t h)
{
    static char b[4][16];
    static int i;
    i = (i + 1) & 3;
    snprintf(b[i], 16, "%u.%u.%u.%u", h >> 24, h >> 16 & 255, h >> 8 & 255, h & 255);
    return b[i];
}
static const char *eps(const struct ep *e)
{
    static char b[64];
    snprintf(b, sizeof b, e->v6 ? "[%s]:%d" : "%s:%d", ep_ip(e), e->port);
    return b;
}

static const char *ip6s(const uint8_t id[4])
{
    static char t[INET6_ADDRSTRLEN];
    uint8_t a[16];
    addr6(id, a);
    return inet_ntop(AF_INET6, a, t, sizeof t);
}

/* ------------------------------------------------------- saved settings */
static void hex(FILE *f, const uint8_t *b, int n)
{
    if (!n) fputc('-', f);
    for (int i = 0; i < n; i++) fprintf(f, "%02x", b[i]);
    fputc(' ', f);
}
static int digit16(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/* reads one hex word; returns its length in bytes, moves *s after it */
static int unhex(const char **s, uint8_t *b, int max)
{
    int n = 0;
    while (**s == ' ') (*s)++;
    if (**s == '-') return (*s)++, 0;
    while (n < max) {
        int hi = digit16((unsigned char)**s), lo;
        if (hi < 0 || (lo = digit16((unsigned char)(*s)[1])) < 0) break;
        b[n++] = (uint8_t)(hi * 16 + lo), *s += 2;
    }
    return n;
}
static void photo_id(struct photo *a)
{
    crypto_blake2b(a->id, 16, a->rgb, PHOTO_BYTES);
    for (int i = 0; i < 16; i++) snprintf(a->hex + i * 2, 3, "%02x", a->id[i]);
}
static struct photo *photo_read(const char *s)
{
    if (strlen(s) != 2 * PHOTO_BYTES) return 0;
    struct photo *a = malloc(sizeof *a);
    if (!a || unhex(&s, a->rgb, PHOTO_BYTES) != PHOTO_BYTES) return free(a), NULL;
    photo_id(a);
    return a;
}
static const char *photo_line(const struct photo *a)
{
    static const char digits[] = "0123456789abcdef";
    static char line[4 + 2 * PHOTO_BYTES + 2] = "pic ";
    for (int i = 0; i < PHOTO_BYTES; i++) {
        line[4 + 2 * i] = digits[a->rgb[i] >> 4];
        line[5 + 2 * i] = digits[a->rgb[i] & 15];
    }
    line[4 + 2 * PHOTO_BYTES] = '\n';
    return line;
}
/* The same ports for TCP and UDP are one rule. Returns -1 when there is no room. */
static int rule_add(struct rule r)
{
    for (int i = 0; i < nrules; i++) if (rules[i].lo == r.lo && rules[i].hi == r.hi) return rules[i].proto |= r.proto, 0;
    if (nrules == MAX_RULES) return -1;
    rules[nrules++] = r;
    return 0;
}
static void rule_del(struct rule r)
{
    for (int i = 0; i < nrules; i++) if (rules[i].lo == r.lo && rules[i].hi == r.hi) {
        rules[i].proto &= (uint8_t)~r.proto;
        if (!rules[i].proto) memmove(rules + i, rules + i + 1, (size_t)(--nrules - i) * sizeof *rules);
        return;
    }
}
/* for news that come from friends, often many at once: one write for all */
static void save_soon(void) { if (!save_at) save_at = now + 1000; }
static int save_state(void)
{
    char tmp[520];
    uint8_t b[CARD_MAX];
    save_at = 0;
    snprintf(tmp, sizeof tmp, "%s.new", state_path);
#ifdef _WIN32
    FILE *f = fopen(tmp, "w"); /* its folder is closed to others */
#else
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    FILE *f = fd < 0 ? 0 : fdopen(fd, "w");
    if (!f && fd >= 0) close(fd);
#endif
    if (!f) {
        say("cannot save the settings: %s", strerror(errno));
        return -1;
    }
    fputs("key ", f);
    for (int i = 0; i < 32; i++) fprintf(f, "%02x", key[i]);
    fprintf(f, "\nport %d\non %d\nopen %d\nlan %d\nrouter %d\nmeet %d\nrelay %d\nrelay_max %d\ntell_online %d\ntell_joined %d\nname %s\n", port, want_on, fw_open, lan_on, door_on, meet_on, carry_on, carry_max, tell_online, tell_joined, my_name);
    if (*must) fprintf(f, "must %s\n", must);
    if (mine_photo) fputs(photo_line(mine_photo), f);
    for (int i = 0; i < nrules; i++)
        for (int p = R_TCP; p <= R_UDP; p++) if (rules[i].proto & p) fprintf(f, "allow %s %d %d\n", p == R_TCP ? "tcp" : "udp", rules[i].lo, rules[i].hi);
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used) {
        struct net *t = &nets[i];
        fprintf(f, "net %d ", t->state == N_PAUSED ? N_MEMBER : t->state);
        hex(f, t->npub, 32), hex(f, t->secret, 16), hex(f, t->owner, 32), hex(f, t->nsec, t->mine ? 64 : 0);
        fprintf(f, "%s\n", t->name);
        if (t->state == N_PAUSED) fputs("paused\n", f); /* an older version does not know it, and connects */
        if (t->mute) fputs("mute\n", f);
        if (t->state == N_JOIN && t->tagged) fputs("guest ", f), hex(f, t->tag, 32), fputs("\n", f);
        if (t->rn) fputs("roster ", f), hex(f, t->ros, t->rn), fputs("\n", f);
    }
    for (int i = 0; i < MAX_PEERS + nspare; i++) {
        const struct card *c = i < MAX_PEERS ? &peers[i].card : &spare[i - MAX_PEERS];
        if (i < MAX_PEERS && (!peers[i].used || !c->n)) continue;
        fputs("card ", f), hex(f, b, card_pack(c, b)), hex(f, c->sig, c->signed_ ? 64 : 0), fputs("\n", f);
    }
    for (int i = 0; i < ntrust; i++) {
        fputs("trust ", f), hex(f, trusts[i].pub, 32), fprintf(f, "%d\n", trusts[i].can);
        if (trusts[i].admin) fputs("trust_admin ", f), hex(f, trusts[i].pub, 32), fputs("\n", f); /* a version that does not know it forgets it, and the person is asked again */
    }
    int bad = fflush(f) || fsync(fileno(f));
    if (fclose(f) || bad || rename(tmp, state_path)) {
        say("cannot save the settings: %s", strerror(errno));
        return -1;
    }
    return 0;
}
static int trust_of(const uint8_t key_of[32]), trust_set(const uint8_t key_of[32], int can);
static void load_net(const char *l), load_paused(void), load_mute(void), load_guest(const char *l), load_roster(const char *l), load_card(const char *l), peers_sync(void);
static void load_state(void)
{
    char *l = 0;
    size_t lcap = 0;
    FILE *f = fopen(state_path, "re");
    int have = 0;
    while (f && getline(&l, &lcap, f) > 0) {
        l[strcspn(l, "\n")] = 0;
        if (!strncmp(l, "key ", 4) && strlen(l) == 68) {
            have = 1;
            for (int i = 0; i < 32; i++) {
                unsigned v;
                if (sscanf(l + 4 + 2 * i, "%2x", &v) != 1) have = 0;
                else key[i] = (uint8_t)v;
            }
            crypto_x25519_public_key(pub, key);
            derive(pub, my_id, &my_ip, &my_under, my_mac);
        } else if (!strncmp(l, "port ", 5)) port = (uint16_t)atoi(l + 5);
        else if (!strncmp(l, "on ", 3)) want_on = l[3] == '1';
        else if (!strncmp(l, "open ", 5)) fw_open = l[5] == '1';
        else if (!strncmp(l, "lan ", 4)) lan_on = l[4] == '1';
        else if (!strncmp(l, "router ", 7)) door_on = l[7] == '1';
        else if (!strncmp(l, "meet ", 5)) meet_on = l[5] == '1';
        /* "carry" and "bridge" of the versions before 0.21.0 are not read: they
         * were on without a question, and nobody had agreed to lend the Internet */
        else if (!strncmp(l, "relay ", 6)) carry_on = l[6] == '1';
        else if (!strncmp(l, "relay_max ", 10)) carry_max = atoi(l + 10);
        else if (!strncmp(l, "tell_online ", 12)) tell_online = l[12] == '1';
        else if (!strncmp(l, "tell_joined ", 12)) tell_joined = l[12] == '1';
        else if (!strncmp(l, "must ", 5)) { /* the update that was asked for came: then this is not newer any more */
            uint8_t v[3];
            if (!ver_read(l + 5, v) && memcmp(v, my_ver, 3) > 0) snprintf(must, sizeof must, "%s", l + 5);
        } else if (!strncmp(l, "name ", 5)) snprintf(my_name, sizeof my_name, "%.32s", l + 5), name_clean(my_name);
        else if (!strncmp(l, "pic ", 4) && !mine_photo) mine_photo = photo_read(l + 4);
        else if (!strncmp(l, "allow ", 6) && strlen(l) > 10) {
            int lo, hi;
            if (sscanf(l + 10, "%d %d", &lo, &hi) == 2 && lo > 0 && hi >= lo && hi < 65536)
                rule_add((struct rule){l[6] == 't' ? R_TCP : R_UDP, (uint16_t)lo, (uint16_t)hi});
        } else if (!strncmp(l, "net ", 4) && have) load_net(l + 4);
        else if (!strcmp(l, "paused")) load_paused();
        else if (!strcmp(l, "mute")) load_mute();
        else if (!strncmp(l, "guest ", 6)) load_guest(l + 6);
        else if (!strncmp(l, "roster ", 7)) load_roster(l + 7);
        else if (!strncmp(l, "card ", 5)) load_card(l + 5);
        else if (!strncmp(l, "trust ", 6) && strlen(l) == 72 && l[71] > '0' && l[71] <= '7') {
            uint8_t k[32];
            int bad = 0;
            for (int i = 0; i < 32; i++) {
                unsigned v;
                if (sscanf(l + 6 + 2 * i, "%2x", &v) != 1) bad = 1;
                else k[i] = (uint8_t)v;
            }
            if (!bad) trust_set(k, l[71] - '0');
        } else if (!strncmp(l, "trust_admin ", 12)) { /* after that one of the same key */
            uint8_t k[32];
            const char *h = l + 12;
            for (int i = 0, ok = unhex(&h, k, 32) == 32; ok && i < ntrust; i++) if (!memcmp(trusts[i].pub, k, 32)) trusts[i].admin = 1;
        }
    }
    int why = errno;
    if (l) explicit_bzero(l, lcap), free(l);
    if (f) fclose(f);
    else if (why != ENOENT) {
        /* never replace an identity that exists but could not be read */
        say("cannot read %s: %s", state_path, strerror(why));
        exit(1);
    }
    if (!have) {
        rnd(key, 32);
        key[0] &= 248, key[31] = (key[31] & 127) | 64;
        crypto_x25519_public_key(pub, key);
        derive(pub, my_id, &my_ip, &my_under, my_mac);
    }
    if (port < 1024) {
        uint16_t r;
        rnd(&r, 2);
        port = (uint16_t)(20000 + r % 12000); /* below the range the kernel hands out */
        have = 0;
    }
    if (!*my_name) {
        char h[65] = "";
        gethostname(h, sizeof h - 1);
        snprintf(my_name, sizeof my_name, "%.32s", *h ? h : "PC");
        name_clean(my_name);
        have = 0;
    }
    if (!have) save_state();
    peers_sync();
    rnd(once, 32);
    crypto_x25519_public_key(once_pub, once);
}

/* ------------------------------------------------------------ firewall */
#define ADD(...) n += (size_t)snprintf(b + n, n < cap ? cap - n : 0, __VA_ARGS__)
#ifdef USER_NET
/* The same protection as below: filter.c looks at every packet of a friend. */
static int firewall(void)
{
    uint64_t alts = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].alt) alts |= (uint64_t)1 << peers[i].alt_at;
    tun_alts(alts), tun_rules(fw_open, lan_on, rules, nrules);
    return 0;
}
static int door_open(const struct door *d) { return tun_door(d->ip, d->port, d->until), 0; }
#else
static int nft(const char *text)
{
    int p[2], st = 0;
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, 0);
        dup2(p[0], 0);
        char *a[] = {"nft", "-f", "-", 0};
        setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
        execvp(a[0], a);
        _exit(127);
    }
    close(p[0]);
    size_t n = strlen(text), at = 0;
    while (pid > 0 && at < n) {
        ssize_t w = write(p[1], text + at, n - at);
        if (w <= 0) break;
        at += (size_t)w;
    }
    close(p[1]);
    if (pid < 0) return -1;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static const char *open_doors(void)
{
    static char b[16 * 64];
    size_t cap = sizeof b, n = 0;
    *b = 0;
    for (int i = 0; i < 16; i++) if (doors[i].until > now + 1000)
        ADD("%s %s . %d timeout %llds", n ? "," : " elements = {", ip4s(doors[i].ip), doors[i].port, (long long)(doors[i].until - now) / 1000);
    if (n) ADD(" }");
    return b;
}
static int door_open(const struct door *d) /* the kernel closes it again by itself */
{
    char l[120];
    snprintf(l, sizeof l, "add element inet elo files { %s . %d timeout 90s }\n", ip4s(d->ip), d->port);
    return nft(l);
}
/* Friends are not strangers, but their PC can get hacked too: by default they
 * reach only the ports chosen here. Nothing passes through this PC to other
 * networks, and tunnel packets are only believed when they come out of the
 * tunnel. WireGuard proves whose tunnel it was, and "who" that the packet
 * inside also says so: nobody speaks with the address of another friend. That
 * one is at the same place in every packet: UDP 8, VXLAN 8, Ethernet 14 bytes.
 * ARP is only needed when something emptied the list of neighbours of this PC. */
static int firewall(void)
{
    size_t cap = 8192 + MAX_PEERS * 640, n = 0;
    int some = 0;
    char *b = malloc(cap);
    if (!b) return -1;
    fw_old = 0;
    ADD("table inet elo\ndelete table inet elo\ntable inet elo {\n"
        " set asked { type inet_service; flags timeout; timeout 15s; }\n"
        " set files { type ipv4_addr . inet_service; flags timeout; timeout 90s;%s }\n", open_doors());
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        uint8_t a[16];
        addr6(peers[i].id, a);
        ADD(" chain f%d {\n  @th,224,16 0x0800 @th,336,32 0x%08x accept\n  @th,224,16 0x0806 @th,304,80 0x", i, peers[i].ip);
        for (int k = 0; k < 6; k++) ADD("%02x", peers[i].mac[k]);
        ADD("%08x accept\n  @th,224,16 0x86dd @th,304,128 0x", peers[i].ip);
        for (int k = 0; k < 16; k++) ADD("%02x", a[k]);
        ADD(" accept\n }\n");
    }
    ADD(" map who { type ipv4_addr : verdict;");
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) ADD("%s %s : jump f%d", some++ ? "," : " elements = {", ip4s(peers[i].under), i);
    ADD("%s }\n"
        " chain input { type filter hook input priority filter - 10; policy accept;\n"
        "  iifname != \"" IF_WG "\" udp dport %d drop\n"
        "  iifname \"" IF_WG "\" udp dport %d ip saddr vmap @who\n"
        "  iifname \"" IF_WG "\" udp dport %d accept\n"
        "  iifname \"" IF_WG "\" drop\n"
        /* every address is fixed by key: nobody announces routers or neighbours here */
        "  iifname \"" IF_NET "\" icmpv6 type { nd-router-solicit, nd-router-advert, nd-neighbor-solicit, nd-neighbor-advert, nd-redirect } drop\n"
        "  iifname \"" IF_NET "\" jump friends\n }\n", some ? " }" : "", VX_PORT, VX_PORT, CTL_PORT);
    ADD(" chain friends {\n");
    if (fw_open) ADD("  accept\n");
    else {
        ADD("  ct state established,related accept\n"
            "  icmp type echo-request accept\n"
            "  icmpv6 type echo-request accept\n"
            "  udp dport @asked accept\n"
            "  ip saddr . tcp dport @files accept\n");
        if (lan_on) ADD("  meta pkttype { broadcast, multicast } meta l4proto udp udp dport 1024-65535 udp dport != { 1900, 3389, 3702, 5353, 5355 } accept\n"); /* not services of the system; filter.c has them too */
        for (int i = 0; i < nrules; i++)
            for (int p = R_TCP; p <= R_UDP; p++) if (rules[i].proto & p) { /* older nft refuses a range of one port */
                ADD("  %s dport %d", p == R_TCP ? "tcp" : "udp", rules[i].lo);
                if (rules[i].hi > rules[i].lo) ADD("-%d", rules[i].hi);
                ADD(" accept\n");
            }
        ADD("  drop\n");
    }
    ADD(" }\n chain forward { type filter hook forward priority filter - 10; policy accept;\n"
        "  iifname { \"" IF_NET "\", \"" IF_WG "\" } drop\n  oifname { \"" IF_NET "\", \"" IF_WG "\" } drop\n }\n");
    /* a game that asked "who is there?" gets the answers on the port it asked
     * from; and only this process speaks for Elo to the friends */
    ADD(" chain output { type filter hook output priority filter; policy accept;\n"
        "  oifname \"" IF_WG "\" udp dport %d meta skuid != %u drop\n"
        "  oifname \"" IF_NET "\" fib daddr type { broadcast, multicast } add @asked { udp sport }\n }\n", CTL_PORT, (unsigned)geteuid());
    ADD(" chain ike { type nat hook prerouting priority dstnat; policy accept;\n"
        "  meta nfproto ipv6 iifname != { \"" IF_NET "\", \"" IF_WG "\" } fib daddr type local udp dport 500 redirect to :%d\n }\n}\n", port);
    int r = n >= cap ? -1 : nft(b);
    if (r) {
        say("nft refused the firewall rules (%d)", r);
        free(b);
        return r;
    }
    /* apart from the protection: older kernels may refuse some of this */
    n = 0;
    ADD("table ip elo4\ndelete table ip elo4\ntable ip elo4 {\n");
    if (lan_on)
        ADD(" chain games { type filter hook output priority filter + 5; policy accept;\n"
            "  oifname != { \"" IF_NET "\", \"" IF_WG "\", \"lo\" } ip daddr 255.255.255.255 udp dport != { 67, 68 } dup to 10.66.255.255 device \"" IF_NET "\"\n"
            "  oifname != { \"" IF_NET "\", \"" IF_WG "\", \"lo\" } ip daddr 224.0.2.60 dup to 10.66.255.255 device \"" IF_NET "\"\n }\n"
            " chain source { type filter hook postrouting priority 90; policy accept;\n"
            "  oifname \"" IF_NET "\" ip saddr != %s ip saddr set %s\n }\n", ip4s(my_ip), ip4s(my_ip));
    /* hard NAT: this friend is reached from the port that got through */
    ADD(" chain altout { type filter hook output priority -310; policy accept;\n");
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && peers[i].alt)
            ADD("  ip daddr %s udp dport %d udp sport %d udp sport set %d\n", ep_ip(&peers[i].alt_ep), peers[i].alt_ep.port, port, peers[i].alt);
    ADD(" }\n chain altin { type filter hook prerouting priority -150; policy accept;\n");
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && peers[i].alt)
            ADD("  ip saddr %s udp sport %d udp dport %d udp dport set %d\n", ep_ip(&peers[i].alt_ep), peers[i].alt_ep.port, peers[i].alt, port);
    ADD(" }\n}\n");
    if (n >= cap || nft(b)) say("nft refused the rules for LAN games");
    free(b);
    return 0;
}
#endif
/* A file was accepted: that friend, and nobody else, may call the port where
 * the window waits for it. */
int chat_door(const uint8_t id[4], uint16_t to)
{
    int at = 0;
    for (int i = 0; i < 16; i++) if (doors[i].until < doors[at].until) at = i;
    for (int i = 0; i < MAX_PEERS; i++) if (is_on && peers[i].used && !memcmp(peers[i].id, id, 4)) {
        doors[at] = (struct door){peers[i].ip, to, now + 90000};
        return door_open(&doors[at]);
    }
    return -1;
}

/* -------------------------------------------------------------- probes */
#ifndef USER_NET
static uint16_t csum(const void *p, size_t n, uint32_t s)
{
    const uint8_t *b = p;
    for (; n > 1; n -= 2, b += 2) s += (uint32_t)b[0] << 8 | b[1];
    if (n) s += (uint32_t)b[0] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}
#endif
/* the address this PC would use to reach e; port 0 */
static int source_for(const struct ep *e, struct ep *src)
{
    struct sockaddr_storage d, s;
    socklen_t n = ep_sa(e, &d), sn = sizeof s;
    int fd = socket(e->v6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), r = -1;
    if (fd < 0) return -1;
    if (!connect(fd, (void *)&d, n) && !getsockname(fd, (void *)&s, &sn)) r = ep_from_sa(src, &s);
    close(fd);
    src->port = 0;
    return r;
}

/* --------------------------------------------------------------- gates */
/* A PC of the same network that does not answer can still be reached through
 * the router: a Wi-Fi for guests and macvtap only keep apart what goes straight
 * from one to the other. While a friend, or a guest that asks to get in, holds
 * a gate, what Elo sends to that address goes to the router. */
static struct gate house; /* the router, and the network of this PC */
static int held;
static uint32_t ip_of(const struct ep *e) { return e->v6 ? 0 : get32(e->a); }
/* another PC of this network, and not the router itself */
static int at_home(uint32_t ip)
{
    return house.gw && !((ip ^ house.local) & house.mask) && ip != house.local && ip != house.gw && ip & ~house.mask && ~(ip | house.mask);
}
static int gate_held(uint32_t ip)
{
    for (int i = 0; held && i < MAX_PEERS; i++) if (peers[i].used && peers[i].gate == ip) return 1;
    for (int i = 0; held && i < MAX_NETS; i++) for (int k = 0; nets[i].used && k < MAX_ASK; k++) if (nets[i].ask[k].used && nets[i].ask[k].gate == ip) return 1;
    return 0;
}
static void gate_hold(uint32_t *mine, uint32_t ip)
{
    uint32_t was = *mine;
    if (was == ip) return;
    if (was) {
        *mine = 0, held--;
        if (!gate_held(was)) gate_set(&house, was, port, 0);
    }
    if (ip && (gate_held(ip) || !gate_set(&house, ip, port, 1))) *mine = ip, held++, dbg("%s: through the router now", ip4s(ip));
}
#ifdef USER_NET
static int raw_send(const struct ep *to, const void *data, size_t len) { return tun_send(to, data, (int)len); }
#else
/* Sends a datagram from the port of WireGuard, which the kernel holds: that
 * needs a raw socket, and the UDP header written here. */
static int raw_send(const struct ep *to, const void *data, size_t len)
{
    uint8_t b[8 + 1400];
    struct sockaddr_storage d;
    uint32_t mark = !to->v6 && gate_held(ip_of(to)) ? GATE_MARK : 0, none = 0;
    if (len > 1400) return -1;
    b[0] = (uint8_t)(port >> 8), b[1] = (uint8_t)port, b[2] = (uint8_t)(to->port >> 8), b[3] = (uint8_t)to->port;
    b[4] = (uint8_t)((len + 8) >> 8), b[5] = (uint8_t)(len + 8), b[6] = b[7] = 0;
    memcpy(b + 8, data, len);
    if (!to->v6) {
        struct ep src = local4;
        if (!mark && source_for(to, &src) < 0) return -1;
        uint8_t ph[12];
        memcpy(ph, src.a, 4), memcpy(ph + 4, to->a, 4);
        ph[8] = 0, ph[9] = IPPROTO_UDP, ph[10] = b[4], ph[11] = b[5];
        uint16_t c = csum(b, len + 8, (uint16_t)~csum(ph, 12, 0));
        if (!c) c = 0xffff;
        b[6] = (uint8_t)(c >> 8), b[7] = (uint8_t)c;
    }
    struct ep t = *to;
    if (t.v6) t.port = 0;
    socklen_t n = ep_sa(&t, &d);
    if (mark) setsockopt(raw4, SOL_SOCKET, SO_MARK, &mark, sizeof mark);
    ssize_t r = sendto(to->v6 ? raw6 : raw4, b, len + 8, MSG_DONTWAIT, (void *)&d, n);
    if (mark) setsockopt(raw4, SOL_SOCKET, SO_MARK, &none, sizeof none);
    return r < 0 ? -1 : 0;
}
#endif
static int tcp_frame(struct tconn *t, const void *p, int n);
static void bridge_out(struct peer *b, struct peer *p, const uint8_t *d, int n);
static void echo(struct peer *p);

static void ctl_send(struct peer *p, const void *b, size_t n);
static void probe(struct peer *p, int type, const uint8_t txid[8], int via, int arg, const struct ep *to)
{
    uint8_t b[PROBE_LEN] = {MAGIC >> 24, MAGIC >> 16 & 255, MAGIC >> 8 & 255, MAGIC & 255, (uint8_t)type};
    memcpy(b + 40, my_ver, 3);
    if (via == V_MEET) b[6] = p->state == S_SEARCH; /* nothing connects us now */
    memcpy(b + 8, my_id, 4), memcpy(b + 12, txid, 8);
    if (to) {
        b[20] = to->v6, memcpy(b + 21, to->a, 16);
        b[37] = (uint8_t)(to->port >> 8), b[38] = (uint8_t)to->port;
        b[5] = via == V_RAW && !to->v6 && gate_held(ip_of(to)); /* this one goes through the router at home */
    }
    crypto_blake2b_keyed(b + 44, 16, p->kw, 32, b, 44);
    crypto_blake2b_keyed(b + 60, 16, p->kp, 32, b, 60);
    if (via == V_RAW) raw_send(to, b, sizeof b);
    else if (via == V_TCP) tcp_frame(&tcps[arg], b, sizeof b);
    else if (via == V_BRIDGE) bridge_out(&peers[arg], p, b, sizeof b);
    else if (via == V_MEET) {
        uint8_t m[5 + PROBE_LEN] = {'W'};
        memcpy(m + 1, p->id, 4), memcpy(m + 5, b, sizeof b), ctl_send(&peers[arg], m, sizeof m);
    }
    else {
        struct sockaddr_storage d;
        socklen_t n = ep_sa(to, &d);
        sendto(arg, b, sizeof b, MSG_DONTWAIT, (void *)&d, n);
    }
}
static void ping(struct peer *p, const struct ep *to) { probe(p, 1, p->txid, V_RAW, 0, to); }

/* ---------------------------------------------------------------- paths */
static int same_home(const struct peer *p)
{
    const struct ep *mine = 0, *his = 0;
    for (int i = 0; i < me.n; i++) if (me.c[i].kind == K_V4) mine = &me.c[i].e;
    for (int i = 0; i < p->card.n; i++) if (p->card.c[i].kind == K_V4) his = &p->card.c[i].e;
    return !mine || !his || ep_same_ip(mine, his);
}
/* The best way first. Each one has a moment for itself, and the next one joins
 * in when nobody answered. The ones before do not stop: a way through two
 * routers only opens while both sides knock. When does this one begin? */
enum { ONLY_LAN = 1500, ONLY_GATE = 2000, ONLY_V6 = 1000, ONLY_IKE = 1000 };
#define GATE_TRY 20000 /* a router that does it answers at once; and a friend that comes later begins the turns again */
static uint32_t home_of(const struct peer *p)
{
    for (int i = 0; i < p->card.n; i++) if (p->card.c[i].kind == K_LAN && at_home(ip_of(&p->card.c[i].e))) return same_home(p) ? ip_of(&p->card.c[i].e) : 0;
    return 0;
}
static int64_t turn_of(const struct peer *p, int kind, const struct ep *e)
{
    int six = 0;
    int64_t t = p->turn;
    if (kind == K_SEEN) kind = e->v6 ? K_V6 : ep_public(e) ? K_V4 : K_LAN;
    if (kind == K_LAN) return t;
    if (home_of(p)) t += ONLY_LAN + ONLY_GATE;
    if (kind == K_V6) return t;
    for (int i = 0; i < p->card.n; i++) if (p->card.c[i].kind == K_V6) six = have6;
    if (six) t += ONLY_V6;
    if (kind == K_V6IKE) return t;
    return six ? t + ONLY_IKE : t;
}
static void gate_tick(struct peer *p)
{
    uint32_t ip = 0, was = p->gate;
    if (p->state != S_SEARCH && !p->bridge && !p->over_tcp) ip = was && ip_of(&p->cur) == was ? was : 0; /* in use */
    else if (ready && now >= p->turn + ONLY_LAN && (now < p->turn + GATE_TRY || !p->admitted)) ip = home_of(p);
    if (ip == was) return;
    gate_hold(&p->gate, ip);
    if (p->gate) p->next_ping = now;
}
static void cand_add(struct peer *p, int kind, const struct ep *e)
{
    int at = p->nc;
    for (int i = 0; i < p->nc; i++) if (ep_eq(&p->cand[i].e, e)) return;
    if (at >= MAX_CAND) { /* the oldest address that was only seen gives its place */
        for (at = 0; at < MAX_CAND && p->cand[at].kind != K_SEEN; at++) {}
        if (at == MAX_CAND) return;
        memmove(p->cand + at, p->cand + at + 1, (size_t)(MAX_CAND - 1 - at) * sizeof *p->cand);
        at = MAX_CAND - 1;
    } else p->nc++;
    p->cand[at] = (struct cand){.kind = (uint8_t)kind, .e = *e};
}
static void cands_from_card(struct peer *p)
{
    p->nc = 0;
    for (int i = 0; i < p->card.n; i++) {
        struct ep e = p->card.c[i].e;
        cand_add(p, p->card.c[i].kind, &e);
        if (p->card.c[i].kind == K_V6) e.port = 500, cand_add(p, K_V6IKE, &e);
        /* The STUN servers never see a port that somebody opened by hand in the
         * router. It lets this PC in from anywhere, also after both got lost. */
        if (p->card.c[i].kind == K_V4 && p->card.port && !(p->card.flags & F_NOUDP)) e.port = p->card.port, cand_add(p, K_OWN, &e);
    }
}
/* The many ports, the same ones for all friends. Most routers give each of them
 * one port outside, whoever it calls. A provider that shares its addresses gives
 * a home a thousand or two, and a home that used them all has no Internet. */
static int pool[NALT], pool_open;
static void ports_off(struct peer *p)
{
    p->ports_until = 0;
    if (!pool_open) return;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].ports_until > now) return;
    for (int i = 0; i < NALT; i++) if (pool[i] >= 0) close(pool[i]);
    pool_open = 0;
}
static void tcp_close(int i)
{
    struct tconn *t = &tcps[i];
    if (t->fd < 0) return;
    close(t->fd), t->fd = -1;
    free(t->in), free(t->out), t->in = t->out = 0;
    for (int k = 0; k < MAX_PEERS; k++) if (peers[k].used && peers[k].tc == i) peers[k].tc = -1;
}
static void tcp_close_peer(struct peer *p)
{
    for (int i = 0; i < MAX_TCP; i++) if (tcps[i].fd >= 0 && tcps[i].peer == (int)(p - peers)) tcp_close(i);
    if (p->relay >= 0) close(p->relay), p->relay = -1;
    free(p->halves), p->halves = 0;
    p->tc = -1, p->over_tcp = 0, p->bridge = p->seen = 0;
}
/* The local socket that WireGuard takes for the friend, when the packets go
 * inside something else. */
static int relay_open(struct peer *p, struct ep *l)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t al = sizeof a;
    if (p->relay < 0) {
        int big = 1 << 20;
        p->relay = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (p->relay < 0) return -1;
        bind(p->relay, (void *)&a, sizeof a);
        setsockopt(p->relay, SOL_SOCKET, SO_RCVBUF, (void *)&big, sizeof big);
        watch_fd(p->relay, T_RELAY, (unsigned)(p - peers), 0);
    }
    if (getsockname(p->relay, (void *)&a, &al)) return -1;
    return ep_from_sa(l, &a);
}
static void relay_in(struct peer *p, const uint8_t *b, int n)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (p->relay >= 0) sendto(p->relay, (const void *)b, (size_t)n, MSG_DONTWAIT, (void *)&a, sizeof a);
}
/* connected, or only changing to a better path */
static int online(const struct peer *p) { return p->state == S_UP || (p->state == S_TRY && p->moving); }
/* still without a direct path: every method goes on, also while a bridge works */
static int wants_path(const struct peer *p) { return p->state == S_SEARCH || (p->state == S_UP && p->bridge); }
/* The friend has Elo open: it knocked here, or a friend of both brought its
 * word, and nobody else can sign that. Over a friend they ask each other every
 * minute at first and every 10 minutes later: the word is good a little longer. */
static int there(const struct peer *p)
{
    return (p->heard && now - p->heard < 90000) || (p->met && now - p->met < (now - p->since > 600000 ? 630000 : 90000));
}
static void anew(struct peer *p) { p->since = p->begun = now; }
/* its word comes when the list had given up: now both are trying */
static void turned_up(struct peer *p) { if (!there(p) && now - p->begun >= 30000) p->begun = now; }
static void search(struct peer *p, int64_t burst)
{
    /* without an address WireGuard does not try by itself: an attempt with no
     * path yet would make the real one wait 5 seconds */
    if (p->state != S_SEARCH) nl_wg_peer(if_wg, p->card.pub, 0, NL_NO_ADDR, 0), p->since = now;
    if (p->state == S_UP || p->moving) dirty = 1, p->begun = now;
    p->moving = 0, p->next_bridge = 0, p->doubt = 0;
    p->next_meet = now + 700, p->met_n = 0;
    p->state = S_SEARCH, p->first_ok = 0, p->ms = -1, p->turn = now;
    for (int i = 0; i < p->nc; i++) p->cand[i].ok = p->cand[i].bad = 0;
    rnd(p->txid, 8), rnd(p->predict_id, 8), rnd(p->guess_id, 8);
    if (now + burst > p->burst) p->burst = now + burst;
    p->next_ping = now;
}
static void wg_kick(struct peer *p)
{
    /* off and on again: the kernel then says hello at once */
    p->kick = 0;
    nl_wg_peer(if_wg, p->card.pub, 0, 0, 0);
    nl_wg_peer(if_wg, p->card.pub, 0, p->under, KEEPALIVE);
}
static void wg_path(struct peer *p, const struct ep *e, int kind)
{
    int r = nl_wg_peer(if_wg, p->card.pub, e, 0, 0);
    dbg("%s: trying %s (%d)", p->card.name, eps(e), r);
    p->moving = p->state == S_UP; /* the friend does not go away meanwhile */
    p->doubt = 0;
    if (!p->bridge) p->quiet = now + 3000; /* what still comes over the bridge must not pull WireGuard back to it */
    p->outside = (struct ep){0};
    p->cur = *e, p->cur_kind = kind, p->state = S_TRY, p->set_at = now, p->rx_set = p->rx;
    /* two handshakes that cross cancel each other: one side starts, the other
     * only does it when nothing came */
    p->kick = now + 2500;
    if (p->moving) p->kick = 0, echo(p); /* the keys are there already: one answer shows that the path works */
    else if (memcmp(my_id, p->id, 4) < 0) wg_kick(p);
    next_wg = now + 150;
}
static int rank(const struct cand *c)
{
    if (c->kind == K_LAN || (!c->e.v6 && !ep_public(&c->e))) return 0;
    return c->e.v6 ? 1 : 2;
}
/* returns when to look again, if a better way still has its moment */
static int64_t choose(struct peer *p)
{
    int best = -1;
    for (int i = 0; i < p->nc; i++)
        if (p->cand[i].ok && now - p->cand[i].ok < 20000 && now >= p->cand[i].bad &&
            (best < 0 || rank(&p->cand[i]) < rank(&p->cand[best]))) best = i;
    if (best < 0) {
        p->first_ok = 0;
        return 0;
    }
    int64_t at = turn_of(p, p->cand[best].kind, &p->cand[best].e);
    if (now < at) return at;
    if (p->alt) p->alt = 0, firewall();
    if (p->over_tcp || p->bridge) tcp_close_peer(p);
    wg_path(p, &p->cand[best].e, p->cand[best].answered);
    p->outside = p->cand[best].outside;
    return 0;
}

/* An authenticated UDP reply includes the source address the friend saw. */
static struct ep as_seen(const uint8_t *b)
{
    struct ep e = {.v6 = b[20], .port = (uint16_t)(b[37] << 8 | b[38])};
    memcpy(e.a, b + 21, 16);
    return e;
}
/* The probe is of this friend. But a version before this one, a newer one or
 * a copy that somebody changed is another program: it gets no answer, and no
 * tunnel, because WireGuard needs the same pass on both sides too. What it
 * says of itself only serves to tell the person here why. */
enum { A_OLD = 1, A_NEW, A_OTHER };
static int apart(struct peer *p, const uint8_t *b, int n)
{
    uint8_t mac[16];
    int what = A_OLD;
    if (n == PROBE_LEN) {
        crypto_blake2b_keyed(mac, 16, p->kw, 32, b, 44);
        if (!crypto_verify16(mac, b + 44)) {
            if (p->apart) p->apart = 0, dirty = 1;
            return 0;
        }
        int newer = memcmp(b + 40, my_ver, 3);
        what = newer < 0 ? A_OLD : newer > 0 ? A_NEW : A_OTHER;
        snprintf(p->ver, sizeof p->ver, "%u.%u.%u", b[40], b[41], b[42]);
    } else *p->ver = 0;
    if (p->apart != what || now - p->apart_at > APART) {
        dirty = 1;
        say("%s: %s, no connection", p->card.name, what == A_OLD ? "an older or changed Elo" : what == A_NEW ? "a newer Elo" : "not the same Elo");
        if (what == A_NEW && !*must && !looks && look_at > now + 5000) look_at = now + 5000;
    }
    p->apart = what, p->apart_at = now;
    return 1;
}
static void on_knock(const uint8_t *b, int n, const struct ep *from);
static void on_probe(const uint8_t *b, int n, const struct ep *from, int via, int arg)
{
    uint8_t mac[16];
    struct peer *p = 0;
    if (n > 8 && b[4] >= 3 && b[4] <= 5 && via == V_RAW) {
        on_knock(b, n, from);
        return;
    }
    if (n != PROBE_LEN && n != PROBE_OLD) return;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && !memcmp(peers[i].id, b + 8, 4)) p = &peers[i];
    if (!p) return;
    crypto_blake2b_keyed(mac, 16, p->kp, 32, b, (size_t)n - 16);
    if (crypto_verify16(mac, b + n - 16) || apart(p, b, n)) return;
    if (via == V_TCP) {
        if (tcps[arg].peer >= 0 && tcps[arg].peer != (int)(p - peers)) return;
        tcps[arg].peer = (int)(p - peers);
    }
    /* It came straight from the PC next door: then the router is not needed. Not
     * again and again, for a network that lets only one of the two through. */
    if (via == V_RAW && p->gate && !b[5] && ip_of(from) == p->gate && now - p->straight > 60000) {
        dbg("%s: straight, without the router", p->card.name);
        p->straight = now, gate_hold(&p->gate, 0);
        if (p->state == S_SEARCH) p->turn = p->next_ping = now;
        else p->doubt = now + PROOF, p->asked = 0; /* it still has to prove that it works both ways */
    }
    if (via == V_ALT && !wants_path(p)) return; /* open for somebody else: this one has its way already */
    if (b[4] == 1) {
        if (via == V_RAW && wants_path(p)) { /* the friend is just back: the best way first, also here */
            if (now - p->heard > 5000 && now - p->turn > 8000) p->turn = now, gate_tick(p);
            turned_up(p), p->heard = now;
        }
        probe(p, 2, b + 12, via, arg, from);
        p->bye = 0;
        if (p->state == S_UP && !(p->bridge && via == V_RAW)) return;
        if (now + 20000 > p->burst) p->burst = now + 20000;
        if (p->next_ping > now + 500) p->next_ping = now + 500;
        if (via == V_RAW) {
            cand_add(p, K_SEEN, from);
            if (now - p->ping_back > 100) p->ping_back = now, ping(p, from);
        } else if (via == V_ALT) probe(p, 1, p->txid, V_ALT, arg, from);
        else if (via == V_BRIDGE && p->state == S_SEARCH) probe(p, 1, p->txid, V_BRIDGE, arg, 0);
        return;
    }
    if (b[4] != 2) return;
    int how = 0;
    if (memcmp(b + 12, p->txid, 8)) {
        if (via != V_RAW) return;
        if (!memcmp(b + 12, p->predict_id, 8)) how = K_PREDICT;
        else if (!memcmp(b + 12, p->guess_id, 8)) how = K_GUESS;
        else return;
    }
    if (p->state == S_UP && !p->over_tcp && !p->bridge) return;
    if (via != V_BRIDGE) p->tried |= 1u << K_ANSWER;
    if (via == V_RAW) {
        cand_add(p, K_SEEN, from);
        for (int i = 0; i < p->nc; i++) if (ep_eq(&p->cand[i].e, from)) {
            struct cand *c = &p->cand[i];
            /* Keep the first proof. A ping back to a discovered port can
             * also succeed before choose() runs. */
            if (!c->ok || now - c->ok >= 20000) {
                dbg("%s: answer from %s", p->card.name, eps(from));
                c->answered = how ? (uint8_t)how : c->kind;
                c->outside = as_seen(b);
            }
            c->ok = now;
        }
        if (!p->first_ok) p->first_ok = now;
    } else if (via == V_ALT && wants_path(p)) {
        struct sockaddr_storage s;
        socklen_t sl = sizeof s;
        struct ep l;
        if (getsockname(arg, (void *)&s, &sl) || ep_from_sa(&l, &s)) return;
        p->alt_ep = *from;
        dbg("%s: got through from local port %d", p->card.name, l.port);
        for (int i = 0; i < NALT; i++) if (pool[i] == arg) pool[i] = -1; /* the others may still need theirs */
        ports_off(p);
#ifdef USER_NET /* the tunnel goes on with this very socket */
        epoll_ctl(ep, EPOLL_CTL_DEL, arg, 0);
        if ((p->alt_at = tun_alt(arg, &p->alt_ep)) < 0) { close(arg); return; }
#else
        close(arg);
#endif
        p->alt = l.port, p->alt_until = now + 10000, p->next_alt = now + 300;
        firewall();
        if (p->bridge) tcp_close_peer(p);
        wg_path(p, &p->alt_ep, K_SEEN);
        p->outside = as_seen(b);
    } else if (via == V_TCP && wants_path(p)) {
        struct ep l;
        if (relay_open(p, &l)) return;
        tcps[arg].up = 1, p->tc = arg, p->over_tcp = 1, p->bridge = 0;
        wg_path(p, &l, K_SEEN);
    } else if (via == V_BRIDGE && p->state == S_SEARCH) {
        struct ep l;
        if (relay_open(p, &l)) return;
        p->bridge = arg + 1;
        /* calls over TCP that are still on their way would take over from UDP when a way opens */
        for (int i = 0; i < MAX_TCP; i++) if (tcps[i].fd >= 0 && tcps[i].peer == (int)(p - peers) && !tcps[i].up) tcp_close(i);
        p->next_tcp = 0;
        dbg("%s: through %s", p->card.name, peers[arg].card.name);
        wg_path(p, &l, K_SEEN);
    }
}

/* ----------------------------------------------------------------- TCP */
static int tcp_slot(int fd, int peer)
{
    for (int i = 0; i < MAX_TCP; i++) if (tcps[i].fd < 0) {
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        tcps[i] = (struct tconn){.fd = fd, .peer = peer, .dialed = peer >= 0, .born = now};
        return i;
    }
    close(fd);
    return -1;
}
static void tcp_events(int i, int out)
{
    struct epoll_event e = {.events = EPOLLIN | (out ? EPOLLOUT : 0u), .data.u64 = (uint64_t)T_TCP << 48 | (uint64_t)i << 24};
    if (epoll_ctl(ep, EPOLL_CTL_MOD, tcps[i].fd, &e)) epoll_ctl(ep, EPOLL_CTL_ADD, tcps[i].fd, &e);
}
static int tcp_flush(struct tconn *t)
{
    while (t->outat < t->outlen) {
        ssize_t n = send(t->fd, t->out + t->outat, (size_t)(t->outlen - t->outat), MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
        t->outat += (int)n;
    }
    t->outat = t->outlen = 0;
    return 0;
}
/* Like UDP: when the connection is full the packet is lost, whole. */
static int tcp_frame(struct tconn *t, const void *p, int n)
{
    if (!t->out && !(t->out = malloc(65536))) return -1;
    if (t->outat) memmove(t->out, t->out + t->outat, (size_t)(t->outlen - t->outat)), t->outlen -= t->outat, t->outat = 0;
    if (t->outlen + n + 2 > 65536) return -1;
    t->out[t->outlen] = (uint8_t)(n >> 8), t->out[t->outlen + 1] = (uint8_t)n;
    memcpy(t->out + t->outlen + 2, p, (size_t)n), t->outlen += n + 2;
    if (tcp_flush(t) < 0) return -1;
    if (t->outlen) tcp_events((int)(t - tcps), 1);
    return 0;
}
static void tcp_hello(int i)
{
    /* who calls says who it is; who answers waits for that */
    struct tconn *t = &tcps[i];
    if (t->peer >= 0) probe(&peers[t->peer], 1, peers[t->peer].txid, V_TCP, i, 0);
}
static void on_tcp(int i, uint32_t ev)
{
    struct tconn *t = &tcps[i];
    if (t->fd < 0) return;
    if (ev & EPOLLOUT) {
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(t->fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) goto gone;
        tcp_events(i, 0);
        if (!t->in) { /* just connected */
            dbg("tcp: connected");
            tcp_hello(i);
        }
        if (tcp_flush(t) < 0) goto gone;
        if (t->outlen) tcp_events(i, 1);
    }
    if (!(ev & (EPOLLIN | EPOLLHUP | EPOLLERR))) return;
    if (!t->in && !(t->in = malloc(16384))) goto gone;
    ssize_t n = recv(t->fd, t->in + t->inlen, (size_t)(16384 - t->inlen), MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) goto gone;
    t->inlen += (int)n;
    int at = 0;
    while (t->inlen - at >= 2) {
        int len = t->in[at] << 8 | t->in[at + 1];
        if (len > 2000 || (t->peer < 0 && len != PROBE_LEN && len != PROBE_OLD)) goto gone;
        if (t->inlen - at < len + 2) break;
        uint8_t *b = t->in + at + 2;
        if ((len == PROBE_LEN || len == PROBE_OLD) && !memcmp(b, (uint8_t[4]){MAGIC >> 24, MAGIC >> 16 & 255, MAGIC >> 8 & 255, MAGIC & 255}, 4)) {
            int fresh = t->peer < 0;
            on_probe(b, len, 0, V_TCP, i);
            if (t->peer < 0) goto gone;
            if (fresh) tcp_hello(i);
        } else if (t->peer >= 0) relay_in(&peers[t->peer], b, len);
        at += len + 2;
    }
    if (at) memmove(t->in, t->in + at, (size_t)(t->inlen - at)), t->inlen -= at;
    return;
gone:;
    int k = t->peer, was = k >= 0 && peers[k].tc == i;
    tcp_close(i);
    if (was && peers[k].over_tcp) {
        tcp_close_peer(&peers[k]);
        search(&peers[k], 60000);
    }
}
static int tcp_socket(int v6)
{
    int one = 1, zero = 0, fd = socket(v6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    if (v6) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof zero);
    struct ep any = {.v6 = (uint8_t)v6, .port = port};
    struct sockaddr_storage s;
    socklen_t n = ep_sa(&any, &s);
    if (bind(fd, (void *)&s, n) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}
static void tcp_listen(int on)
{
    if (!on) {
        if (tlisten >= 0) close(tlisten), tlisten = -1;
        return;
    }
    if (tlisten >= 0) return;
    tlisten = tcp_socket(1);
    if (tlisten < 0) tlisten = tcp_socket(0);
    if (tlisten >= 0 && !listen(tlisten, 8)) watch_fd(tlisten, T_TLISTEN, 0, 0);
}
static void tcp_dial(struct peer *p)
{
    struct ep to[8];
    int n = 0;
    for (int i = 0; i < MAX_TCP; i++) /* calls nobody answered */
        if (tcps[i].fd >= 0 && tcps[i].peer == (int)(p - peers) && !tcps[i].up && now - tcps[i].born > 3500) tcp_close(i);
    for (int i = 0; i < p->card.n && n < 5; i++) {
        struct ep e = p->card.c[i].e;
        int k = p->card.c[i].kind;
        if (k == K_LAN && !same_home(p)) continue;
        if (k == K_MAPPED) continue; /* the router opens it for UDP only: strangers get no answer there */
        if (k == K_V4 && p->card.tcp) e.port = p->card.tcp, to[n++] = e;
        if (k != K_V4) e.port = p->card.port;
        if (!n || !ep_eq(&to[n - 1], &e)) to[n++] = e;
    }
    for (int i = 0; i < n; i++) {
        struct sockaddr_storage s;
        socklen_t sl = ep_sa(&to[i], &s);
        int fd = tcp_socket(to[i].v6);
        if (fd < 0) continue;
        if (connect(fd, (void *)&s, sl) < 0 && errno != EINPROGRESS) {
            close(fd);
            continue;
        }
        int c = tcp_slot(fd, (int)(p - peers));
        if (c >= 0) tcp_events(c, 1), p->tried |= 1u << K_TCP;
    }
}
static int wait_for(int fd, int what, int ms)
{
    struct pollfd f = {.fd = fd, .events = (short)what};
    return poll(&f, 1, ms) > 0;
}
/* UDP is blocked: learn the public TCP port, and keep that connection open so
 * the router keeps the port */
static void tcp_stun(void)
{
    static const uint8_t q[20] = {0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42, 'e', 'l', 'o'};
    struct sockaddr_storage s;
    if (!tcp_srv.port || tstun >= 0) return;
    tstun = tcp_socket(tcp_srv.v6);
    if (tstun < 0) return;
    socklen_t n = ep_sa(&tcp_srv, &s);
    uint8_t b[256];
    ssize_t r = -1;
    if ((!connect(tstun, (void *)&s, n) || errno == EINPROGRESS) && wait_for(tstun, POLLOUT, 2000) &&
        send(tstun, q, 20, MSG_NOSIGNAL) == 20 && wait_for(tstun, POLLIN, 2000)) r = recv(tstun, b, sizeof b, 0);
    for (int i = 20; r > 0 && i + 12 <= r; i += 4 + ((b[i + 2] << 8 | b[i + 3]) + 3) / 4 * 4)
        if (b[i] == 0 && b[i + 1] == 0x20 && b[i + 5] == 1) {
            tcp_seen = (struct ep){.port = (uint16_t)((b[i + 6] << 8 | b[i + 7]) ^ 0x2112)};
            for (int k = 0; k < 4; k++) tcp_seen.a[k] = b[i + 8 + k] ^ q[4 + k];
        }
    if (!tcp_seen.port) close(tstun), tstun = -1;
    dbg("tcp: public address %s", eps(&tcp_seen));
}

/* ------------------------------------------------------- my own addresses */
static int local_addrs(void)
{
    struct ep a, b, o4 = local4, o6 = local6;
    ep_parse(&a, "1.1.1.1", 9), ep_parse(&b, "2606:4700:4700::1111", 9);
    memset(&local4, 0, sizeof local4), memset(&local6, 0, sizeof local6);
    have4 = !source_for(&a, &local4);
    have6 = !source_for(&b, &local6) && ep_public(&local6);
    if (!have6) memset(&local6, 0, sizeof local6);
    int changed = memcmp(&o4, &local4, sizeof o4) || memcmp(&o6, &local6, sizeof o6);
    if (changed) was4 = o4, was6 = o6;
    return changed;
}
/* A PC can have several addresses. The one for new connections changes while
 * the old one goes on, as the temporary ones of IPv6 do every day. */
#ifndef USER_NET
static int still_mine(struct ep e)
{
    struct sockaddr_storage s;
    e.port = 0;
    socklen_t n = ep_sa(&e, &s);
    int fd = socket(e.v6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int ok = fd >= 0 && !bind(fd, (void *)&s, n);
    if (fd >= 0) close(fd);
    return ok;
}
#endif
/* a search begins again for who was reached through a router that is gone */
static void way_lost(struct peer *p);
static void gates_shut(void)
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].gate) {
        if (peers[i].state != S_SEARCH && !peers[i].bridge) way_lost(&peers[i]);
        gate_hold(&peers[i].gate, 0);
    }
    for (int i = 0; i < MAX_NETS; i++) for (int k = 0; k < MAX_ASK; k++) gate_hold(&nets[i].ask[k].gate, 0);
}
static void home_look(void)
{
    struct gate g;
    gate_find(&local4, &g);
    if (memcmp(&g, &house, sizeof g)) gates_shut(), house = g;
}
/* whether the way of this friend can go on after the change */
static int way_stays(const struct peer *p)
{
    const struct ep *was = p->cur.v6 ? &was6 : &was4;
#ifdef USER_NET /* the packets leave from the address that the system prefers now */
    return !memcmp(was, p->cur.v6 ? &local6 : &local4, sizeof *was);
#else /* the kernel goes on with the one it was using */
    return still_mine(*was);
#endif
}
static void ctl_send(struct peer *p, const void *b, size_t n);
static void sync_with(struct peer *p), ask_soon(struct peer *p);
static void hello(struct peer *p)
{
    uint8_t b[1 + CARD_SIGNED] = {'H'};
    ctl_send(p, b, 1 + (size_t)card_signed(&me, b + 1));
}
/* one of the two has another public address: what goes over the old one has a moment to show that it still works */
static void way_doubt(struct peer *p)
{
    if (p->state == S_UP && !p->bridge && !p->doubt && (p->over_tcp || (!p->cur.v6 && ep_public(&p->cur)))) p->doubt = now + PROOF, p->asked = 0;
}
/* 2: another public address, 1: only another port */
static int public_moved(const struct card *a, const struct card *b)
{
    const struct ep *x = 0, *y = 0;
    for (int i = 0; i < a->n; i++) if (a->c[i].kind == K_V4) x = &a->c[i].e;
    for (int i = 0; i < b->n; i++) if (b->c[i].kind == K_V4) y = &b->c[i].e;
    return !x || !y || ep_eq(x, y) ? 0 : ep_same_ip(x, y) ? 1 : 2;
}
static void make_card(void)
{
    struct card c = {.port = port, .stamp = (uint32_t)(wall() / 1000)};
    struct ep e, v4[2];
    int n4 = 0;
    memcpy(c.pub, pub, 32);
    strcpy(c.name, my_name);
    hard = 0;
    for (int i = 0; i < nstun; i++) if (stuns[i].ok && !stuns[i].seen.v6 && n4 < 2) v4[n4++] = stuns[i].seen;
    if (n4 == 2 && v4[0].port != v4[1].port) {
        int d = v4[1].port - v4[0].port;
        hard = 1, c.flags |= F_HARD;
        if (d >= -64 && d <= 64) c.delta = (int16_t)d;
    }
#define PUT(k, x) (c.c[c.n].kind = (k), c.c[c.n].e = (x), c.n++)
    if (have4 && !ep_public(&local4)) e = local4, e.port = port, PUT(K_LAN, e);
    if (have6) e = local6, e.port = port, PUT(K_V6, e);
    if (n4 && ep_public(&v4[0])) PUT(K_V4, v4[n4 - 1]);
    else if (have4 && ep_public(&local4)) e = local4, e.port = port, PUT(K_V4, e);
    else if (tcp_seen.port && ep_public(&tcp_seen)) PUT(K_V4, tcp_seen);
    if (mapped.port && ep_public(&mapped) && !(n4 && ep_eq(&mapped, &v4[n4 - 1]))) PUT(K_MAPPED, mapped);
    if (udp_dead) c.flags |= F_NOUDP;
    c.tcp = tcp_seen.port;
    int same = c.flags == me.flags && c.tcp == me.tcp && c.n == me.n && c.delta == me.delta && !strcmp(c.name, me.name);
    for (int i = 0; same && i < c.n; i++) same = c.c[i].kind == me.c[i].kind && ep_eq(&c.c[i].e, &me.c[i].e);
    if (same && have_card) return;
    if (c.stamp <= me.stamp) c.stamp = me.stamp + 1;
    card_sign(&c, key);
    /* Another public address, most of the time a router that started again: what
     * goes over the old one is over. No need to wait until the silence says so. */
    int moved = have_card ? public_moved(&me, &c) : 0;
    for (int i = 0; moved && i < MAX_PEERS; i++) if (peers[i].used) {
        if (moved == 2) way_doubt(&peers[i]);
        peers[i].hope = now + FRESH; /* who is looking for this PC calls the old port */
    }
    me = c, have_card = 1;
    dirty = 1;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state == S_UP) hello(&peers[i]), ask_soon(&peers[i]);
}
static void stun_send(struct stun *s)
{
    uint8_t q[20] = {0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};
    memcpy(q + 8, s->txid, 12);
    raw_send(&s->srv, q, 20);
}
/* Every server is asked again, in one short measurement on the usual socket: for
 * a confirmation, and when one of them says that the address changed. What the
 * others said before is then as old as that address. Keep the last working
 * addresses if no server answers. */
static int confirm_stun(void)
{
    if (confirm_until) return 1;
    confirm_wait = confirm_got = 0;
    for (int i = 0; have4 && i < nstun; i++) if (!stuns[i].srv.v6) {
        confirm_wait |= 1u << i;
        rnd(stuns[i].txid, 12);
        stun_send(&stuns[i]);
    }
    if (!confirm_wait) return 0;
    confirm_until = now + 500;
    return 1;
}
static void on_stun(const uint8_t *b, int n)
{
    struct stun *s = 0;
    if (n < 20 || b[0] != 1 || b[1] != 1) return;
    for (int i = 0; i < nstun; i++) if (!memcmp(stuns[i].txid, b + 8, 12)) s = &stuns[i];
    if (!s) return;
    for (int i = 20; i + 12 <= n;) {
        int t = b[i] << 8 | b[i + 1], l = b[i + 2] << 8 | b[i + 3];
        if (i + 4 + l > n) return;
        if ((t == 0x20 || t == 1) && (l == 8 || l == 20)) {
            struct ep e = {.v6 = l == 20};
            e.port = (uint16_t)(b[i + 6] << 8 | b[i + 7]);
            memcpy(e.a, b + i + 8, l == 20 ? 16 : 4);
            if (t == 0x20) {
                e.port ^= 0x2112;
                for (int k = 0; k < (l == 20 ? 16 : 4); k++) e.a[k] ^= b[4 + k];
            }
            int changed = !s->ok || !ep_eq(&e, &s->seen);
            if (changed && s->ok && hard && !udp_dead && ep_same_ip(&e, &s->seen)) return; /* another port each time: only the address is news */
            int again = changed && s->ok && ready && !e.v6 && !confirm_until;
            s->ok = 1, s->seen = e;
            if (again) { /* what the others said is old now */
                for (int k = 0; k < nstun; k++) if (&stuns[k] != s && !stuns[k].srv.v6) stuns[k].ok = 0;
                confirm_stun();
            }
            if (confirm_until) confirm_got |= confirm_wait & (1u << (s - stuns));
            if (udp_dead) udp_dead = 0, changed = 1;
            if (changed && ready) card_dirty = 1;
            return;
        }
        i += 4 + (l + 3) / 4 * 4;
    }
}
#ifdef _WIN32
static void helper_stop(void) { helper_kill(), helper_fd = -1; }
static void helper_go(const char *job)
{
    if (helper_fd >= 0 || helper_spawn(port, stun_arg, job)) return;
    helper_fd = 0, helper_len = 0;
}
#else
#define helper_read(b, n) read(helper_fd, b, n)
static void helper_stop(void)
{
    if (helper_fd >= 0) close(helper_fd), helper_fd = -1;
    if (helper_pid > 0) kill(helper_pid, SIGKILL);
}
static void helper_wait(int ms)
{
    struct pollfd p = {helper_fd, POLLIN, 0};
    if (helper_fd >= 0) poll(&p, 1, ms); /* it says nothing, and hangs up at the end */
}
static void helper_go(const char *job)
{
    int p[2];
    if (helper_fd >= 0 || pipe2(p, O_CLOEXEC) < 0) return;
    helper_pid = fork();
    if (helper_pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        explicit_bzero(key, sizeof key);
        close(p[0]);
        /* nothing else of this process: a copy of a socket would keep its port busy */
        if (dup2(p[1], 3) == 3) p[1] = 3, close_range(4, ~0u, 0);
        helper_run(p[1], port, stun_arg, job);
        _exit(0);
    }
    close(p[1]);
    if (helper_pid < 0) {
        close(p[0]);
        return;
    }
    helper_fd = p[0], helper_len = 0;
    fcntl(helper_fd, F_SETFL, O_NONBLOCK);
    watch_fd(helper_fd, T_HELPER, 0, 0);
}
#endif
/* The same number for as long as this PC has its key: after a restart too, the
 * router knows who opened the port. */
static const char *helper_job(const char *what)
{
    static char b[96];
    uint8_t k[12];
    crypto_blake2b_keyed(k, 12, key, 32, (const uint8_t *)"router", 6);
    int n = snprintf(b, sizeof b, "%s ", what);
    for (int i = 0; i < 12; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%02x", k[i]);
    if (*what == 'c') snprintf(b + n, sizeof b - (size_t)n, " %s %d %s %d", *map_how ? map_how : "-", mapped.port, *pin_how ? pin_how : "-", pin_id);
    return b;
}
static void helper_start(void)
{
    if (helper_closing) helper_stop();
    helper_closing = 0;
    helper_go(door_on ? helper_job("open") : "names");
    next_helper = now + 25 * 60000;
}
static void door_forget(void) { memset(&mapped, 0, sizeof mapped), *map_how = *pin_how = *map_no = 0, pin_ok = pin_id = 0; }
/* the port in the router goes with the program, not an hour later */
static void door_shut(void)
{
    helper_stop();
    if (*map_how || *pin_how) helper_go(helper_job("close")), helper_closing = 1;
    door_forget();
}
static void refresh(void)
{
    /* the network changed: everything known about it is old */
    dbg("network: looking again");
    ready = 0, resolved = 0, nstun = 0, stun_tries = 0, udp_dead = 0;
    confirm_wait = confirm_got = 0;
    memset(&tcp_seen, 0, sizeof tcp_seen);
    memset(&tcp_srv, 0, sizeof tcp_srv);
    door_forget();
    if (tstun >= 0) close(tstun), tstun = -1;
    helper_stop();
    local_addrs(), home_look();
    for (int i = 0; i < nstun; i++) stuns[i].ok = 0;
    helper_start();
    next_stun = now + 100;
    /* A connection that works is not thrown away: it may be on an address that
     * did not change, or on one that is still there. It has a moment to prove it. */
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        struct peer *p = &peers[i];
        int inside = p->over_tcp || p->bridge; /* its address is a socket of this PC */
        p->tried = 0, p->retry_until = 0;
        if (p->state == S_UP && (inside || way_stays(p))) p->doubt = now + PROOF, p->asked = 0;
        else search(p, 120000);
    }
    dirty = 1;
}
static void helper_line(char *l)
{
    char a[80], h[16];
    int p;
    if (!strcmp(l, "resolved")) {
        resolved = 1, next_stun = now;
    } else if (sscanf(l, "stun %79s %d", a, &p) == 2) {
        struct ep e;
        if (ep_parse(&e, a, p)) return;
        for (int i = 0; i < nstun; i++) if (ep_eq(&stuns[i].srv, &e)) return;
        if (nstun < 4) {
            stuns[nstun].srv = e, stuns[nstun].ok = 0;
            rnd(stuns[nstun].txid, 12);
            nstun++;
        }
    } else if (sscanf(l, "tcpstun %79s %d", a, &p) == 2) {
        if (!tcp_srv.port || tcp_srv.v6) ep_parse(&tcp_srv, a, p); /* IPv4 is what needs it */
    } else if (sscanf(l, "map %15s %79s %d", h, a, &p) == 3) {
        ep_parse(&mapped, a, p);
        strcpy(map_how, h), *map_no = 0;
        dbg("router: %s opened %s", h, eps(&mapped));
        card_dirty = dirty = 1;
    } else if (sscanf(l, "shut %15s", h) == 1) {
        dbg("router: no port, %s", h);
        if (*h == 'r') memset(&mapped, 0, sizeof mapped), *map_how = 0, card_dirty = 1;
        if (!*map_how) snprintf(map_no, sizeof map_no, "%.9s", h), dirty = 1; /* silent this time: what it opened may still be there */
    } else if (sscanf(l, "pin %15s %d", h, &p) == 2) {
        pin_ok = 1, pin_id = p, dirty = 1, strcpy(pin_how, h);
        dbg("router: %s opened IPv6", h);
    }
}
static void on_helper(void)
{
    ssize_t n = helper_read(helper_buf + helper_len, sizeof helper_buf - 1 - (size_t)helper_len);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0 || helper_len + n >= (int)sizeof helper_buf - 1) {
        helper_stop();
        if (helper_closing) { helper_closing = 0; return; }
        if (!resolved) resolved = 1, next_stun = now;
        if (!nstun && next_helper > now + 30000) next_helper = now + 30000; /* no DNS yet */
        return;
    }
    helper_len += (int)n, helper_buf[helper_len] = 0;
    char *s = helper_buf, *e;
    while ((e = strchr(s, '\n'))) *e = 0, helper_line(s), s = e + 1;
    helper_len -= (int)(s - helper_buf);
    memmove(helper_buf, s, (size_t)helper_len);
}
static int anyone(int up)
{
    int n = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && online(&peers[i]) == up) n++;
    return n;
}
static int watched(void)
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].watch) return 1;
    return 0;
}
static void stun_tick(void)
{
    if (now < next_stun) return;
    if (ready) {
        /* Keep the public port alive and notice when it changes. Also with
         * everybody connected: a router that starts again is not seen from this
         * PC, and the friends hear of the new address over whoever is still there. */
        next_stun = now + (anyone(0) || watched() ? 20000 : 30000);
        static int one; /* each time another one, should the first stop answering */
        for (int i = 0; i < nstun; i++) if (!stuns[(one + i) % nstun].srv.v6) { stun_send(&stuns[one = (one + i) % nstun]), one++; break; }
        if (udp_dead) for (int i = 0; i < nstun; i++) stun_send(&stuns[i]);
        return;
    }
    if (!resolved) {
        next_stun = now + 300;
        return;
    }
    int missing = 0, got = 0;
    for (int i = 0; i < nstun; i++) {
        if (stuns[i].ok) got++;
        else if (stuns[i].srv.v6 ? have6 : have4) missing++;
    }
    if ((missing && stun_tries < 8)) {
        for (int i = 0; i < nstun; i++) if (!stuns[i].ok) stun_send(&stuns[i]);
        stun_tries++, next_stun = now + 400;
        return;
    }
    ready = 1, next_stun = now + 20000;
    udp_dead = nstun && !got && (have4 || have6);
    if (udp_dead) say("UDP does not get out of this network, TCP will be tried"), tcp_stun();
    make_card();
    dirty = 1;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state != S_UP) search(&peers[i], 120000);
}

/* ------------------------------------------------------ friend to friend */
#ifdef USER_NET
static void ctl_send(struct peer *p, const void *b, size_t n) { if (is_on) tun_ctl_send(p->under, b, (int)n); }
#else
static void ctl_send(struct peer *p, const void *b, size_t n)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(CTL_PORT), .sin_addr.s_addr = htonl(p->under)};
    if (ctl >= 0) sendto(ctl, b, n, MSG_DONTWAIT, (void *)&a, sizeof a);
}
#endif
static struct peer *by_pub(const uint8_t k[32])
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && !memcmp(peers[i].card.pub, k, 32)) return &peers[i];
    return 0;
}
static void peer_kernel(struct peer *p, int add), peer_wg(struct peer *p);
static void ctl_send(struct peer *p, const void *b, size_t n);

/* ------------------------------------------------------------- networks */
static void clients_event(const char *line);
static struct net *net_by_key(const uint8_t k[32])
{
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && !memcmp(nets[i].npub, k, 32)) return &nets[i];
    return 0;
}
static int member(const struct net *t, const uint8_t k[32])
{
    for (int i = 0; i < t->n; i++) if (!memcmp(t->m[i], k, 32)) return i;
    return -1;
}
static int together(const struct peer *a, const struct peer *b)
{
    for (int i = 0; i < MAX_NETS; i++)
        if (nets[i].used && nets[i].state == N_MEMBER && member(&nets[i], a->card.pub) >= 0 && member(&nets[i], b->card.pub) >= 0) return 1;
    return 0;
}
static int only_paused(const uint8_t k[32])
{
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && nets[i].state == N_PAUSED && member(&nets[i], k) >= 0) return 1;
    return 0;
}
/* the newest card of each */
static void spare_put(const struct card *c)
{
    int i = 0;
    while (i < nspare && memcmp(spare[i].pub, c->pub, 32)) i++;
    if (i == nspare) {
        struct card *more = realloc(spare, (size_t)(nspare + 1) * sizeof *spare);
        if (!more) return;
        spare = more, spare[nspare++] = *c;
    } else if (c->stamp > spare[i].stamp) spare[i] = *c;
}
static int spare_take(const uint8_t k[32], struct card *c)
{
    for (int i = 0; i < nspare; i++) if (!memcmp(spare[i].pub, k, 32)) return *c = spare[i], spare[i] = spare[--nspare], 1;
    return 0;
}
static void net_ids(struct net *t) { crypto_blake2b(t->id, 8, t->npub, 32); }

/* list: 1, key of the network, version, name, members (the owner first), signature */
static int roster_read(struct net *t, const uint8_t *b, int n)
{
    if (n < 1 + 32 + 4 + 1 + 1 + 64 || n > ROSTER_MAX || b[0] != 1 || memcmp(b + 1, t->npub, 32)) return -1;
    int nl = b[37];
    if (nl > NAME_MAX_LEN || n < 39 + nl + 64) return -1;
    int c = b[38 + nl];
    if (c < 1 || c > MAX_MEMBERS || n != 39 + nl + 32 * c + 64) return -1;
    if (crypto_eddsa_check(b + n - 64, t->npub, b, (size_t)(n - 64))) return -1;
    t->ver = (uint32_t)b[33] << 24 | (uint32_t)b[34] << 16 | (uint32_t)b[35] << 8 | b[36];
    memcpy(t->name, b + 38, (size_t)nl), t->name[nl] = 0;
    name_clean(t->name);
    t->n = c;
    memcpy(t->m, b + 39 + nl, (size_t)c * 32);
    memcpy(t->owner, t->m[0], 32);
    memmove(t->ros, b, (size_t)n), t->rn = n;
    return 0;
}
static void roster_sign(struct net *t)
{
    uint8_t *b = t->ros;
    uint32_t v = (uint32_t)(wall() / 1000);
    int nl = (int)strlen(t->name), n = 0;
    t->ver = v > t->ver ? v : t->ver + 1;
    b[n++] = 1;
    memcpy(b + n, t->npub, 32), n += 32;
    for (int i = 24; i >= 0; i -= 8) b[n++] = (uint8_t)(t->ver >> i);
    b[n++] = (uint8_t)nl;
    memcpy(b + n, t->name, (size_t)nl), n += nl;
    b[n++] = (uint8_t)t->n;
    memcpy(b + n, t->m, (size_t)t->n * 32), n += t->n * 32;
    crypto_eddsa_sign(b + n, t->nsec, b, (size_t)n);
    t->rn = n + 64;
}
/* A list of more than about 30 members does not fit in one packet of the tunnel. */
#define PIECE 1100
static void send_roster(struct peer *p, const struct net *t)
{
    uint8_t b[1201] = {'N'};
    if (t->rn < (int)sizeof b) { /* the only form that versions before 0.6.0 know */
        memcpy(b + 1, t->ros, (size_t)t->rn);
        ctl_send(p, b, (size_t)t->rn + 1);
        return;
    }
    int all = (t->rn + PIECE - 1) / PIECE;
    b[0] = 'P', memcpy(b + 1, t->id, 8), memcpy(b + 9, t->ros + 33, 4);
    for (int i = 0; i < all; i++) {
        int n = i < all - 1 ? PIECE : t->rn - i * PIECE;
        b[13] = (uint8_t)(i << 4 | (all - 1));
        memcpy(b + 14, t->ros + i * PIECE, (size_t)n);
        ctl_send(p, b, (size_t)n + 14);
    }
}
/* only as the friend signed it: this PC could not make up another one, and neither can the ones that pass it on */
static void send_card(struct peer *to, const struct peer *x)
{
    uint8_t b[1 + CARD_SIGNED] = {'M'};
    if (x->card.n && x->card.signed_) ctl_send(to, b, 1 + (size_t)card_signed(&x->card, b + 1));
}
static void photo_forget(struct peer *p)
{
    if (p->photo) dirty = 1;
    free(p->photo), p->photo = 0, p->missing = 0, p->request_at = 0;
}
/* The first exchange of features tells us whether the other end understands
 * photos. Only then, and only for a member, append an id to the list. All
 * zeroes means the owner has no photo or removed it. */
static const uint8_t no_photo[16];
static int photo_notice(struct peer *p, const uint8_t id[16])
{
    if (p->photo && !memcmp(p->photo->id, id, 16)) return 0;
    if (!p->photo && !memcmp(id, no_photo, 16)) return 0;
    photo_forget(p);
    if (!memcmp(id, no_photo, 16) || !(p->photo = calloc(1, sizeof *p->photo))) return 1;
    memcpy(p->photo->id, id, 16), p->missing = PHOTO_ALL, p->attempts = 0, p->request_at = now;
    return 1;
}
/* 'A' id[16] missing[4], 'a' id[16] index pixels. Both directions use
 * the existing encrypted control channel. Never serve another PC's photo. */
static void photo_in(struct peer *p, const uint8_t *b, int n)
{
    if (!p->admitted || !p->photos || p->state != S_UP) return;
    if (b[0] == 'A') {
        if (n == 21 && mine_photo && !memcmp(mine_photo->id, b + 1, 16)) p->sending |= get32(b + 17) & PHOTO_ALL;
        return;
    }
    if (n != 18 + PHOTO_PART || b[17] >= PHOTO_PARTS || !(p->missing & (1u << b[17])) || memcmp(p->photo->id, b + 1, 16)) return;
    memcpy(p->photo->rgb + PHOTO_PART * b[17], b + 18, PHOTO_PART);
    p->missing &= ~(1u << b[17]);
    if (!p->missing) {
        p->request_at = 0;
        photo_id(p->photo);
        if (memcmp(p->photo->id, b + 1, 16)) photo_forget(p);
        else dirty = 1;
    }
}
static void photo_tick(struct peer *p)
{
    if (p->request_at && now >= p->request_at) {
        if (p->attempts >= 12) photo_forget(p);
        else {
            uint8_t b[21] = {'A'};
            memcpy(b + 1, p->photo->id, 16), put32(b + 17, p->missing);
            ctl_send(p, b, sizeof b);
            p->request_at = now + 750 + 150 * p->attempts++;
        }
    }
    if (p->sending && now >= p->send_at) { /* leave room for the game */
        uint8_t b[18 + PHOTO_PART] = {'a'};
        memcpy(b + 1, mine_photo->id, 16);
        int left = 3;
        for (int i = 0; i < PHOTO_PARTS && left; i++) if (p->sending & (1u << i)) {
            b[17] = (uint8_t)i;
            memcpy(b + 18, mine_photo->rgb + PHOTO_PART * i, PHOTO_PART);
            ctl_send(p, b, sizeof b);
            p->sending &= ~(1u << i), left--;
        }
        p->send_at = now + 40;
    }
}
/* -------------------------------------------------------------- the bridge */
/* Two friends that cannot reach each other, and a third one that both are
 * connected to and whose person agreed to lend its Internet. The last thing
 * that is tried, when no direct way opened. What goes over the bridge is what
 * would go over the Internet: probes, and packets that WireGuard already
 * encrypted for the other end. The one in the middle has no key to them. It
 * sees who talks to whom and how much, and it can only lose them.
 *   'X' to[4] seq[2] part data...    carry this
 *   'Y' from[4] seq[2] part data...  this was carried
 *   'x' to[4]                        I cannot
 * part: 0 whole, 1 and 2 the halves of a packet that does not fit in one
 * message of the tunnel. There is never a second bridge on the way. */
#define BRIDGE_FIT (WG_MTU - 28 - 8)
static struct peer *by_id(const uint8_t id[4])
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && !memcmp(peers[i].id, id, 4)) return &peers[i];
    return 0;
}
static int beside_me(const struct peer *p) { return p->used && p->admitted && online(p) && !p->bridge; }
static void bridge_out(struct peer *b, struct peer *p, const uint8_t *d, int n)
{
    uint8_t m[8 + BRIDGE_FIT] = {'X'};
    if (!beside_me(b) || n < 1 || n > 2 * BRIDGE_HALF) return;
    memcpy(m + 1, p->id, 4), p->seq++, m[5] = (uint8_t)(p->seq >> 8), m[6] = (uint8_t)p->seq;
    int all = n > BRIDGE_FIT ? 2 : 1, a = all == 2 ? (n + 1) / 2 : n;
    m[7] = all == 2, memcpy(m + 8, d, (size_t)a), ctl_send(b, m, (size_t)a + 8);
    if (all == 2) m[7] = 2, memcpy(m + 8, d + a, (size_t)(n - a)), ctl_send(b, m, (size_t)(n - a) + 8);
}
/* The limit that the person set, in Mbit/s. What is above it waits a moment for
 * its turn, and is lost when too much waits already: the two ends slow down as
 * with any full line. The small packets always pass: they are what keeps the
 * connection alive. */
static struct { uint8_t to[4], b[8 + BRIDGE_FIT]; int n; } late[512];
static int late_at, late_n;
static int64_t late_bytes, room, room_at; /* what waits, and what may go now */
static int64_t late_rate(void) { return (int64_t)carry_max * 125; } /* bytes in a ms */
static int64_t late_most(void) { return late_rate() * 100 > 64000 ? late_rate() * 100 : 64000; } /* in a burst, and waiting */
static int64_t late_go(void) /* returns when the next one can go */
{
    if (!late_n && !carry_max) return now + 3600000;
    room += (now - room_at) * late_rate(), room_at = now;
    if (room > late_most()) room = late_most();
    for (; late_n; late_n--, late_at = (late_at + 1) % 512) {
        int n = late[late_at].n;
        if (carry_max && room < n) return now + (n - room + late_rate() - 1) / late_rate();
        struct peer *d = by_id(late[late_at].to);
        if (carry_on && d && beside_me(d)) ctl_send(d, late[late_at].b, (size_t)n);
        room -= n, late_bytes -= n;
    }
    return now + 3600000;
}
/* 1: it waits, or is lost */
static int too_much(const struct peer *d, const uint8_t *b, int n)
{
    if (!carry_max || n <= 200) return 0;
    late_go();
    if (!late_n && room >= n) return room -= n, 0;
    if (late_n == 512 || late_bytes + n > late_most() || n > (int)sizeof late->b) return 1;
    int at = (late_at + late_n++) % 512;
    memcpy(late[at].to, d->id, 4), memcpy(late[at].b, b, (size_t)n), late[at].n = n, late_bytes += n;
    return 1;
}
static void bridge_carry(struct peer *p, uint8_t *b, int n)
{
    struct peer *d = by_id(b + 1);
    if (carry_on && d && d != p && d->bridged && beside_me(p) && beside_me(d) && together(p, d)) {
        p->carry_at = d->carry_at = now;
        b[0] = 'Y', memcpy(b + 1, p->id, 4);
        if (!too_much(d, b, n)) ctl_send(d, b, (size_t)n);
    } else if (now - p->gone_at > 500) {
        b[0] = 'x', p->gone_at = now, ctl_send(p, b, 5);
    }
}
static void bridge_search(struct peer *p)
{
    tcp_close_peer(p), search(p, 60000);
}
/* this friend carries nothing any more */
static void bridge_lost(const struct peer *b)
{
    int at = (int)(b - peers) + 1;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].bridge == at) bridge_search(&peers[i]);
}
static void bridge_in(struct peer *b, const uint8_t *m, int n)
{
    struct peer *p = by_id(m + 1);
    const uint8_t *d = m + 8;
    uint8_t whole[2 * BRIDGE_HALF];
    int part = m[7];
    /* with a friend before 0.21.0 at the other end it may come through somebody who never said yes */
    if (!p || p == b || !p->admitted || !b->carry || !beside_me(b) || !together(p, b) || part > 2) return;
    n -= 8;
    if (part) {
        uint16_t seq = (uint16_t)(m[5] << 8 | m[6]);
        if (n > BRIDGE_HALF || (!p->halves && !(p->halves = calloc(8, sizeof *p->halves)))) return;
        struct half *h = &p->halves[seq & 7];
        if (h->seq != seq) h->have = 0, h->seq = seq;
        memcpy(h->b[part - 1], d, (size_t)n), h->n[part - 1] = (uint16_t)n, h->have |= (uint8_t)part;
        if (h->have != 3) return;
        memcpy(whole, h->b[0], h->n[0]), memcpy(whole + h->n[0], h->b[1], h->n[1]);
        d = whole, n = h->n[0] + h->n[1], h->have = 0;
    }
    if (n == PROBE_LEN && d[0] == MAGIC >> 24) { /* no packet of WireGuard starts like this */
        on_probe(d, n, 0, V_BRIDGE, (int)(b - peers));
        return;
    }
    struct ep l;
    if (p->over_tcp || now < p->quiet || relay_open(p, &l)) return;
    p->seen = (int)(b - peers) + 1;
    relay_in(p, d, n);
}
/* asks up to four friends at a time to carry a probe; the first answer wins */
static void bridge_try(struct peer *p)
{
    static int turn;
    int n = 0;
    for (int i = 0; i < MAX_PEERS && n < 4; i++) {
        int at = (i + turn) % MAX_PEERS;
        struct peer *b = &peers[at];
        if (b == p || !b->carry || !beside_me(b) || !together(b, p)) continue;
        probe(p, 1, p->txid, V_BRIDGE, at, 0);
        if (++n == 4) turn = at + 1;
    }
}

/* ------------------------------------------------------- the meeting point */
/* A friend of both tells one that the other is looking for it, and brings the
 * answer. Then both knock at the same moment, on the newest addresses, and the
 * friend is out of it: nothing of what they say to each other passes there.
 *   'W' to[4] probe[76]     tell this one
 *   'w' from[4] probe[76]   this one told you
 * The probe is signed for the other end (6: I look for you, 7: I heard it). */
static void meet_ask(struct peer *p)
{
    int n = 0;
    p->next_meet = now + 15000; /* nobody to ask yet; on_about() makes it sooner */
    for (int i = 0; i < MAX_PEERS && n < 2; i++) {
        struct peer *f = &peers[i];
        if (f == p || !f->meets || !beside_me(f) || !together(f, p)) continue;
        probe(p, 6, p->txid, V_MEET, i, 0), n++;
    }
    if (n) p->next_meet = now + (now - p->since > 600000 ? 600000 : p->met_n++ < 3 ? 2500 : 60000); /* the friend may not know both yet */
}
static void meet_pass(struct peer *p, uint8_t *b, int n)
{
    struct peer *d = by_id(b + 1);
    if (!meet_on || !d || d == p || !d->knows || !beside_me(p) || !beside_me(d) || !together(p, d)) return;
    send_card(d, p), send_card(p, d);
    b[0] = 'w', memcpy(b + 1, p->id, 4), ctl_send(d, b, (size_t)n);
}
static void meet_in(struct peer *f, const uint8_t *b)
{
    struct peer *p = by_id(b + 1);
    uint8_t mac[16];
    b += 5;
    if (!p || p == f || !p->admitted || !beside_me(f) || !together(p, f) || b[0] != MAGIC >> 24 || memcmp(b + 8, p->id, 4)) return;
    crypto_blake2b_keyed(mac, 16, p->kp, 32, b, PROBE_LEN - 16);
    if (crypto_verify16(mac, b + PROBE_LEN - 16) || apart(p, b, PROBE_LEN) || (b[4] != 6 && (b[4] != 7 || memcmp(b + 12, p->txid, 8)))) return;
    if (b[4] == 6) {
        if (now - p->met < 500) return; /* two friends told it */
        probe(p, 7, b + 12, V_MEET, (int)(f - peers), 0);
        /* It lost me, and this side did not notice yet: a new address, most of the time. */
        if (p->state == S_UP && b[6] && !p->doubt) p->doubt = now + PROOF, p->asked = 0;
    }
    dbg("%s: met at %s", p->card.name, f->card.name);
    turned_up(p), p->met = now, p->bye = 0;
    if (!wants_path(p)) return;
    if (now - p->turn > 8000) p->turn = now;
    if (now + 20000 > p->burst) p->burst = now + 20000;
    p->next_ping = now, p->next_tcp = 0;
}

/* What this Elo is and has, how new the lists are that I share with this friend,
 * and how old the addresses of the members that I am still looking for. All of
 * it can get lost on the way: it is asked for until an answer shows that there
 * is nothing left to tell.
 *   'F' features how nets (id[8] version[4])... (member[4] stamp[4])... */
enum { CHAT = 1, PHOTOS = 2, PHOTO_ID = 4, VOICE = 8, SCREEN = 16, GATHER = 32, CARRY = 64, BRIDGED = 128 };
/* answer me; I just sent you something, ask again; and since 0.21.0, whether this PC is a meeting point, lends its Internet, and understands the first;
 * and since 0.25.0, whether this Elo knows what a request to use the PC is, and whether this friend needs no answer to it;
 * and since 0.27.0, whether that can also be as administrator, as on Windows */
enum { ASK = 1, MORE = 2, MEET = 4, LEND = 8, KNOWS = 16, REMOTE = 32, LETS = 64, ADMIN = 128 };
#ifdef _WIN32
#define MY_ADMIN ADMIN
#else
#define MY_ADMIN 0
#endif
static int trust_of(const uint8_t key_of[32])
{
    for (int i = 0; i < ntrust; i++) if (!memcmp(trusts[i].pub, key_of, 32)) return trusts[i].can;
    return 0;
}
static int trust_admin(const uint8_t key_of[32])
{
    for (int i = 0; i < ntrust; i++) if (!memcmp(trusts[i].pub, key_of, 32)) return trusts[i].admin;
    return 0;
}
static int trust_set(const uint8_t key_of[32], int can) /* -1 when there is no room */
{
    int i = 0;
    while (i < ntrust && memcmp(trusts[i].pub, key_of, 32)) i++;
    if (!can) {
        if (i < ntrust) trusts[i] = trusts[--ntrust];
        return 0;
    }
    if (i == MAX_TRUST) return -1;
    if (i == ntrust) memcpy(trusts[ntrust++].pub, key_of, 32), trusts[i].admin = 0;
    trusts[i].can = can;
    return 0;
}
static void about(struct peer *p, int how)
{
    char v[] = "V?" ELO_VERSION;
    uint8_t b[1150 + 16] = {'F', (uint8_t)(CHAT | PHOTOS | VOICE | SCREEN | GATHER | BRIDGED | (carry_on ? CARRY : 0)), (uint8_t)(how | KNOWS | REMOTE | MY_ADMIN | (meet_on ? MEET : 0) | (carry_on ? LEND : 0) | (trust_of(p->card.pub) ? LETS : 0))};
    int n = 4;
    v[1] = in6_on ? '6' : '4';
    ctl_send(p, v, sizeof v - 1);
    for (int i = 0; i < MAX_NETS; i++) {
        const struct net *t = &nets[i];
        int in = t->state == N_MEMBER && member(t, p->card.pub) >= 0, joining = t->state == N_JOIN && !memcmp(t->owner, p->card.pub, 32);
        if (t->used && (in || joining)) memcpy(b + n, t->id, 8), put32(b + n + 8, in ? t->ver : 0), n += 12, b[3]++;
    }
    memcpy(b + n, p->id, 4), put32(b + n + 4, (uint32_t)p->card.stamp), n += 8; /* its own card may have got lost too */
    int k = 0;
    for (; k < MAX_PEERS && n + 8 <= (int)sizeof b - 16; k++) {
        struct peer *x = &peers[(k + p->list_at) % MAX_PEERS];
        if (!x->used || x == p || x->state == S_UP || !together(p, x)) continue;
        memcpy(b + n, x->id, 4), put32(b + n + 4, x->card.n ? (uint32_t)x->card.stamp : 0), n += 8;
    }
    if (k < MAX_PEERS) b[2] |= MORE; /* the rest the next time */
    p->list_at = (p->list_at + k) % MAX_PEERS;
    if (p->admitted && p->photos) {
        b[1] |= PHOTO_ID;
        memcpy(b + n, mine_photo ? mine_photo->id : no_photo, 16), n += 16;
    }
    ctl_send(p, b, (size_t)n);
}
static void on_about(struct peer *p, const uint8_t *b, int n)
{
    int same = 1, sent = 0, at = 3;
    uint64_t told = 0; /* each list and each member once, whatever the message repeats */
    uint8_t seen[MAX_PEERS / 8 + 1] = {0};
    if (p->chat != (b[0] & CHAT)) p->chat = b[0] & CHAT, dirty = 1;
    if (p->voice != (b[0] & VOICE)) p->voice = b[0] & VOICE, dirty = 1;
    if (p->group != (b[0] & GATHER)) p->group = b[0] & GATHER, dirty = 1;
    if (p->screen != (b[0] & SCREEN)) p->screen = b[0] & SCREEN, dirty = 1;
    p->bridged = b[0] & BRIDGED;
    int how = n > 1 ? b[1] : 0, soon = !p->meets && how & MEET;
    p->meets = how & MEET, p->knows = how & KNOWS;
    if (p->remote != (how & REMOTE) || p->lets != (how & LETS) || p->admin != (how & ADMIN)) p->remote = how & REMOTE, p->lets = how & LETS, p->admin = how & ADMIN, dirty = 1;
    p->helps = p->meets || b[0] & CARRY;
    if (soon) for (int i = 0; i < MAX_PEERS; i++) if (peers[i].next_meet > now + 300) peers[i].next_meet = now + 300;
    /* before 0.21.0 it was on for everybody: that is not a yes */
    if (p->carry != (how & LEND)) {
        p->carry = how & LEND;
        if (!p->carry) bridge_lost(p);
        else for (int i = 0; i < MAX_PEERS; i++) peers[i].next_bridge = 0;
    }
    int first = !p->photos && (b[0] & PHOTOS), changed = 0;
    p->photos = b[0] & PHOTOS;
    if (!p->photos) photo_forget(p), p->sending = 0;
    if (b[0] & PHOTO_ID) {
        if (!p->photos || n < 19 || n - 19 < b[2] * 12) return;
        n -= 16;
        if (p->admitted) changed = photo_notice(p, b + n);
    }
    p->lists = n >= 3;
    if (n < 3) return; /* 0.6.0 says no more than this */
    for (int k = 0; k < b[2] && at + 12 <= n; k++, at += 12) for (int i = 0; i < MAX_NETS; i++) {
        struct net *t = &nets[i];
        uint32_t v = get32(b + at + 8), mine = t->state == N_MEMBER ? t->ver : 0; /* 0: joining, no list yet */
        if (!t->used || t->state == N_OUT || t->state == N_PAUSED || memcmp(t->id, b + at, 8) || v == mine || (mine && member(t, p->card.pub) < 0)) continue;
        if (v < mine && !(told >> i & 1)) send_roster(p, t), told |= (uint64_t)1 << i, sent = 1;
        same = 0;
    }
    for (int k = at; k + 8 <= n; k += 8) if (!memcmp(b + k, my_id, 4) && have_card && me.stamp > get32(b + k + 4)) { hello(p), sent = 1; break; }
    for (; at + 8 <= n; at += 8) for (int i = 0; i < MAX_PEERS; i++) {
        struct peer *x = &peers[i];
        if (!x->used || x == p || memcmp(x->id, b + at, 4) || !x->card.n || !x->card.signed_ || x->card.stamp <= (int64_t)get32(b + at + 4) || seen[i / 8] >> i % 8 & 1 || !together(p, x)) continue;
        send_card(p, x), seen[i / 8] |= (uint8_t)(1 << i % 8), sent = 1;
    }
    if (b[1] & ASK) {
        if (now >= p->told_at) about(p, sent || b[1] & MORE ? MORE : 0), p->told_at = now + 200;
    } else if (same && !sent && !(b[1] & MORE) && *p->ver) p->ask_at = 0;
    if (first && p->admitted && p->state == S_UP) about(p, ASK), ask_soon(p);
    else if (changed) ask_soon(p); /* two changes may have crossed on the way */
}
static void ask_soon(struct peer *p) { p->ask_gap = 1000, p->ask_at = now + p->ask_gap + p->id[0] * 4; }
static void tell_roster(const struct net *t, const struct peer *but)
{
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && &peers[i] != but && peers[i].state == S_UP && member(t, peers[i].card.pub) >= 0) send_roster(&peers[i], t), ask_soon(&peers[i]);
}
/* A friend just connected: my addresses, the lists we share, and where the
 * other members are. This is how members meet without exchanging codes. */
static void sync_with(struct peer *p)
{
    about(p, 0);
    hello(p);
    for (int i = 0; i < MAX_NETS; i++)
        if (nets[i].used && nets[i].state == N_MEMBER && member(&nets[i], p->card.pub) >= 0) send_roster(p, &nets[i]);
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && &peers[i] != p && together(p, &peers[i])) send_card(p, &peers[i]);
}
static int card_same(const struct card *a, const struct card *b);
/* returns 1 when it was news */
static int card_news(struct peer *x, const struct card *c, const struct peer *from)
{
    /* or the one that is here already, and now with the signature: the others can have it too */
    int proof = c->stamp == x->card.stamp && c->signed_ && !x->card.signed_;
    if ((c->stamp <= x->card.stamp && !proof) || c->stamp > wall() / 1000 + 86400) return 0;
    int same = card_same(c, &x->card), moved = public_moved(c, &x->card) == 2;
    x->card = *c;
    if (!same) {
        cands_from_card(x), save_soon(), dirty = 1;
        if (is_on && x->state != S_UP && from != x) anew(x), x->bye = 0, search(x, 120000);
        else if (is_on && moved && from != x) way_doubt(x);
    }
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && &peers[i] != x && &peers[i] != from && peers[i].state == S_UP && together(&peers[i], x)) send_card(&peers[i], x), ask_soon(&peers[i]);
    return 1;
}
static int peer_new(const uint8_t k[32], int admitted);
static void client_send(struct client *c, const char *s);
static struct peer *peer_find(const char *who);
enum { G_CALL = 1, G_RING = 2, G_SHARE = 4 };
static int group_doing(int flag);
static int group_busy(void);
#include "voice.h"
static void group_in(struct peer *p, const uint8_t *b, int n);
static void plug_in(struct peer *p, const uint8_t *b, int n);
static void plug_up(struct peer *p);
static void plug_client_gone(struct client *c);
static void group_end(int flags, const char *why);
static void group_peer_gone(struct peer *p);
static void group_client_gone(struct client *c);
static void group_leave_net(const struct net *t);
static int group_status(const struct net *t, char *b, size_t cap);

/* what WireGuard has for a friend that is not reached over UDP */
static int relay_pump(struct peer *p)
{
    int sent = 0;
    uint8_t d[2048];
    struct sockaddr_in s;
    socklen_t sl = sizeof s;
    for (int m = 0; m < 64 && p->relay >= 0; m++) {
        ssize_t r = recvfrom(p->relay, d, sizeof d, MSG_DONTWAIT, (void *)&s, &sl);
        if (r <= 0) break;
        if (s.sin_port != htons(port) || r > 2000) continue;
        if (p->bridge) bridge_out(&peers[p->bridge - 1], p, d, (int)r), sent++;
        else if (p->tc >= 0) tcp_frame(&tcps[p->tc], d, (int)r), sent++;
    }
    return sent;
}
/* The last words to a friend leave before it is forgotten. On a busy PC the
 * kernel takes longer to give back what goes over a bridge. */
static void let_out(struct peer *p)
{
    for (int i = 0; i < 10; i++) {
        usleep(30000);
        if ((!p->bridge && !p->over_tcp) || relay_pump(p)) return;
    }
}
static void peer_drop(struct peer *p)
{
    if (voice.peer == p) voice_end("lost", 'H');
    group_peer_gone(p);
    photo_forget(p), chat_forget(p->id), bridge_lost(p);
    if (p->state == S_UP) ctl_send(p, "B", 1), let_out(p);
    if (p->card.n && only_paused(p->card.pub)) spare_put(&p->card);
    ports_off(p), tcp_close_peer(p);
    peer_kernel(p, 0);
    gate_hold(&p->gate, 0);
    int had = p->alt;
    memset(p, 0, sizeof *p);
    if (had) firewall();
}
/* the friends of this PC are the members of its networks, nobody else */
static void peers_sync(void)
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        struct peer *p = &peers[i];
        int joining = 0;
        p->admitted = 0;
        for (int k = 0; k < MAX_NETS; k++) if (nets[k].used) {
            if (nets[k].state == N_MEMBER && member(&nets[k], p->card.pub) >= 0) p->admitted = 1;
            if (nets[k].state == N_JOIN && !memcmp(nets[k].owner, p->card.pub, 32)) joining = 1;
        }
        if (!p->admitted && !joining) peer_drop(p);
        else if (!p->admitted) photo_forget(p), p->sending = 0;
    }
    for (int i = nspare; i--;) if (!only_paused(spare[i].pub)) {
        int wanted = 0; /* the network is on again: peer_new() takes it. Or it was left */
        for (int k = 0; k < MAX_NETS; k++) wanted |= nets[k].used && nets[k].state == N_MEMBER && member(&nets[k], spare[i].pub) >= 0;
        if (!wanted || by_pub(spare[i].pub)) spare[i] = spare[--nspare];
    }
    for (int i = ntrust; i--;) {
        int known = 0; /* a network that is off for now does not count as gone */
        for (int k = 0; k < MAX_NETS; k++) known |= nets[k].used && nets[k].state != N_OUT && member(&nets[k], trusts[i].pub) >= 0;
        if (!known) trusts[i] = trusts[--ntrust];
    }
    for (int k = 0; k < MAX_NETS; k++) if (nets[k].used) {
        struct net *t = &nets[k];
        if (t->state == N_JOIN && !by_pub(t->owner)) peer_new(t->owner, 0);
        for (int i = 0; t->state == N_MEMBER && i < t->n; i++)
            if (memcmp(t->m[i], pub, 32) && !by_pub(t->m[i])) peer_new(t->m[i], 1);
    }
    dirty = 1;
}
static void on_roster(struct peer *p, const uint8_t *b, int n)
{
    struct net *t = n > 37 ? net_by_key(b + 1) : 0;
    if (!t || t->state == N_OUT) return;
    uint32_t v = (uint32_t)b[33] << 24 | (uint32_t)b[34] << 16 | (uint32_t)b[35] << 8 | b[36];
    if (v < t->ver) send_roster(p, t); /* the friend missed something */
    if (v <= t->ver) return;
    uint8_t was[MAX_MEMBERS][32];
    int had = t->n;
    memcpy(was, t->m, (size_t)had * 32);
    if (roster_read(t, b, n)) return;
    if (member(t, pub) < 0) {
        t->state = N_OUT, t->n = 0;
        say("%s: this PC is no longer a member", t->name);
    } else if (t->state != N_PAUSED) { /* paused: a friend of another network brought the new list, for later */
        if (t->state == N_JOIN) say("%s: joined", t->name);
        t->state = N_MEMBER;
        /* Who was removed hears it from here too: the owner may only have reached
         * it over this PC, which is about to forget it. */
        for (int i = 0; i < had; i++) {
            struct peer *x = member(t, was[i]) < 0 ? by_pub(was[i]) : 0;
            if (x && x != p && x->state == S_UP) send_roster(x, t), let_out(x);
        }
        tell_roster(t, p), ask_soon(p);
    }
    peers_sync(), save_soon();
}
/* id[8] version[4] which and how many, piece. The signature is on the whole
 * list, so a wrong piece only means to start again. */
static void on_roster_part(struct peer *p, const uint8_t *b, int n)
{
    struct net *t = 0;
    if (n < 14) return;
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && !memcmp(nets[i].id, b, 8)) t = &nets[i];
    uint32_t v = (uint32_t)b[8] << 24 | (uint32_t)b[9] << 16 | (uint32_t)b[10] << 8 | b[11];
    int at = b[12] >> 4, all = (b[12] & 15) + 1;
    b += 13, n -= 13;
    if (!t || t->state == N_OUT || at >= all || (at < all - 1 ? n != PIECE : n > PIECE) || at * PIECE + n > ROSTER_MAX) return;
    if (v < t->ver && !at) send_roster(p, t); /* the friend missed something */
    if (v <= t->ver) return;
    if (!t->part && !(t->part = malloc(ROSTER_MAX))) return;
    if (v != t->part_ver || all != t->part_n) t->part_ver = v, t->part_n = all, t->part_have = 0;
    memcpy(t->part + at * PIECE, b, (size_t)n), t->part_have |= 1u << at;
    if (at == all - 1) t->part_len = at * PIECE + n;
    if (t->part_have != (1u << all) - 1) return;
    uint8_t *whole = t->part;
    t->part = 0, t->part_have = 0, t->part_ver = 0;
    if (!memcmp(whole + 1, t->npub, 32)) on_roster(p, whole, t->part_len);
    free(whole);
}
static void expel(struct net *t, int at)
{
    struct peer *p = by_pub(t->m[at]);
    memmove(t->m[at], t->m[at + 1], (size_t)(t->n - 1 - at) * 32), t->n--;
    rnd(t->secret, 16); /* invitations sent before stop working */
    roster_sign(t);
    if (p && p->state == S_UP) send_roster(p, t), let_out(p); /* before the bridge learns to drop it */
    tell_roster(t, 0);
    peers_sync(), save_state();
}

/* ---- codes ---- */
/* Four codes, and none of them can be read by who only finds it:
 *   C_CODE    of the new member: a public key that lives until Elo closes
 *   C_INVITE  of the owner: the network and where this PC is, sealed to that key
 *   C_REPLY   of the new member, when the request does not arrive by itself
 *   C_CONFIRM after acceptance: the signed list and helpers or a fresh owner card
 * All of them begin with the kind and the mark of this Elo (HEAD), and what is
 * inside opens only with the same pass. 2 to 7 were the ones before 0.28.0. */
enum { C_CODE = 8, C_INVITE, C_REPLY, C_CONFIRM };
#define HEAD 3
static void code_head(uint8_t *b, int kind) { b[0] = (uint8_t)kind, memcpy(b + 1, code_mark, 2); }
static const char *code_open(uint8_t b[BLOB_MAX], const char *text, int *n)
{
    *n = code_read(b, text);
    if (*n <= HEAD) return "code";
    return b[0] >= 2 && b[0] < C_CODE ? "old_code" : b[0] < C_CODE ? "code" : memcmp(b + 1, code_mark, 2) ? "other_elo" : b[0] > C_CONFIRM ? "code" : 0;
}
/* The secret of one invitation comes from the code it was made for, the secret
 * of the network and the private key of the network. The owner keeps nothing
 * for each guest, and an invitation of before does not lead to it. */
static void guest_secret(const struct net *t, const uint8_t tag[32], uint8_t out[16])
{
    uint8_t m[48];
    memcpy(m, t->secret, 16), memcpy(m + 16, tag, 32);
    crypto_blake2b_keyed(out, 16, t->nsec, 64, m, 48);
    crypto_wipe(m, 48);
}
static void seal_key(const uint8_t secret[16], const struct net *t, uint8_t k[32]) { crypto_blake2b_keyed(k, 32, secret, 16, t->npub, 32); }
/* the card of this PC, readable only by who made the invitation:
 * id of the network 8, code 32, nonce 24, mac 16, photo 16 and signed card */
#define SEAL_MAX (8 + 32 + 24 + 16 + 16 + CARD_SIGNED)
static int seal(const struct net *t, uint8_t *o)
{
    uint8_t k[32], c[16 + CARD_SIGNED] = {0};
    int h = 8, n = 0;
    memcpy(o, t->id, 8);
    if (t->tagged) {
        memcpy(o + 8, t->tag, 32), h = 40, n = 16;
        if (mine_photo) memcpy(c, mine_photo->id, 16);
    }
    n += card_signed(&me, c + n);
    seal_key(t->secret, t, k);
    crypto_blake2b_keyed(o + h, 24, k, 32, c, (size_t)n); /* same card, same code */
    crypto_aead_lock(o + h + 40, o + h + 24, k, o + h, o, (size_t)h, c, (size_t)n);
    crypto_wipe(k, 32);
    return h + 40 + n;
}
/* for the owner; k: the key of this guest */
static int unseal(const struct net *t, struct card *c, uint8_t face[16], uint8_t k[32], const uint8_t *b, int n)
{
    uint8_t g[16], o[16 + CARD_SIGNED];
    if (n <= 96 || n > SEAL_MAX || memcmp(b, t->id, 8)) return -1;
    guest_secret(t, b + 8, g), seal_key(g, t, k);
    crypto_wipe(g, 16);
    if (crypto_aead_unlock(o, b + 64, k, b + 40, b, 40, b + 80, (size_t)(n - 80)) || card_proved(c, o + 16, n - 96)) return -1;
    memcpy(face, o, 16);
    return 0;
}
/* The key between the code of the guest and a key made for one invitation, for two with the same pass. */
static int invite_key(uint8_t k[32], const uint8_t mine[32], const uint8_t his[32], const uint8_t one[32], const uint8_t guest[32])
{
    static const uint8_t none[32];
    uint8_t m[96];
    crypto_x25519(m, mine, his);
    int bad = !crypto_verify32(m, none); /* not a key at all */
    memcpy(m + 32, one, 32), memcpy(m + 64, guest, 32);
    crypto_blake2b_keyed(k, 32, pass, 32, m, 96);
    crypto_wipe(m, 96);
    return bad ? -1 : 0;
}
static const uint8_t no_nonce[24]; /* each of those keys is used once */
static void guest_code(char out[CODE_MAX])
{
    uint8_t b[HEAD + 32];
    code_head(b, C_CODE), memcpy(b + HEAD, once_pub, 32);
    code_write(b, sizeof b, out);
}
/* key made for this invitation 32, mac 16, then sealed: key of the network 32,
 * secret 16, name, card */
#define INVITE_HEAD (HEAD + 48)
static const char *invite_code(const struct net *t, const char *text, char out[CODE_MAX])
{
    uint8_t g[BLOB_MAX], b[BLOB_MAX], p[BLOB_MAX], one[32], k[32];
    const uint8_t *guest = g + HEAD;
    int n, nl = (int)strlen(t->name);
    const char *err = code_open(g, text, &n);
    if (err) return err;
    if (g[0] != C_CODE || n != HEAD + 32) return "not_code";
    if (!memcmp(guest, once_pub, 32)) return "own_code";
    if (!ready || !have_card) return "starting";
    code_head(b, C_INVITE);
    rnd(one, 32);
    crypto_x25519_public_key(b + HEAD, one);
    int bad = invite_key(k, one, guest, b + HEAD, guest);
    crypto_wipe(one, 32);
    if (bad) return "code";
    memcpy(p, t->npub, 32), guest_secret(t, guest, p + 32);
    p[48] = (uint8_t)nl, memcpy(p + 49, t->name, (size_t)nl), n = 49 + nl;
    n += card_pack(&me, p + n);
    crypto_aead_lock(b + INVITE_HEAD, b + HEAD + 32, k, no_nonce, b, HEAD + 32, p, (size_t)n);
    crypto_wipe(k, 32), crypto_wipe(p, sizeof p);
    code_write(b, INVITE_HEAD + n, out);
    return 0;
}
static void reply_code(const struct net *t, char out[CODE_MAX])
{
    uint8_t b[HEAD + SEAL_MAX];
    code_head(b, C_REPLY);
    code_write(b, HEAD + seal(t, b + HEAD), out);
}

/* When the owner and the guest cannot reach each other, the first signed
 * list cannot travel inside their tunnel. Deliver it to the accepted PC by
 * the same copy/paste route as the reply. No change to the bridge protocol.
 * Header: random nonce (24), tag (16). Inside: timestamp, list length,
 * signed list, then up to three length-prefixed cards of willing bridges, each
 * one signed by its PC. A zero first length instead means one byte of previous
 * results and the owner's card to the end of the message. */
#define CONFIRM_HEAD (HEAD + 40)
#define CONTACTS 3
enum { TRIED_UDP = 1, TRIED_TCP = 2, GOT_ANSWER = 4 };
_Static_assert(CONFIRM_HEAD + 6 + ROSTER_MAX + CONTACTS * (2 + CARD_SIGNED) <= BLOB_MAX, "confirmation fits");
static void confirm_key(uint8_t k[32], const struct net *t, const struct peer *other)
{
    uint8_t context[16 + 32 + 32] = "elo confirm 1";
    memcpy(context + 16, t->npub, 32), memcpy(context + 48, t->owner, 32);
    crypto_blake2b_keyed(k, 32, other->kw, 32, context, sizeof context);
}
/* Copy and paste each start a burst. Keep candidates that already answered,
 * and leave a handshake in progress alone. This is no proof of presence. */
static void confirm_retry(struct peer *p, unsigned results)
{
    if (!is_on || p->state != S_SEARCH) return;
    p->bye = 0, p->begun = p->next_ping = now, p->next_tcp = 0;
    if (p->burst < now + 120000) p->burst = now + 120000;
    /* If UDP went unanswered or TCP had its turn already, both PCs can
     * start TCP on the next common four-second beat while UDP continues. */
    if ((results & TRIED_TCP) || ((results & TRIED_UDP) && !(results & GOT_ANSWER))) p->retry_until = now + 120000;
    dirty = 1;
}
static const char *confirm_code(struct client *defer, const struct net *t, struct peer *guest, char out[CODE_MAX])
{
    if (!t || !t->mine || t->state != N_MEMBER || !t->rn || !guest || member(t, guest->card.pub) <= 0) return "unknown";
    uint8_t b[BLOB_MAX], plain[BLOB_MAX], k[32];
    code_head(b, C_CONFIRM);
    put32(plain, (uint32_t)(wall() / 1000));
    plain[4] = (uint8_t)(t->rn >> 8), plain[5] = (uint8_t)t->rn;
    memcpy(plain + 6, t->ros, (size_t)t->rn);
    int n = 6 + t->rn, count = 0;
    for (int i = 1; i < t->n && count < CONTACTS; i++) {
        struct peer *p = by_pub(t->m[i]);
        if (!p || p == guest || !beside_me(p) || !p->helps || !p->card.n || !p->card.signed_) continue;
        int len = card_signed(&p->card, plain + n + 2);
        plain[n] = (uint8_t)(len >> 8), plain[n + 1] = (uint8_t)len;
        n += 2 + len, count++;
        send_card(p, guest), ask_soon(p);
    }
    if (!count) {
        if (!ready || !have_card) return "starting";
        if (defer && confirm_stun()) {
            memcpy(defer->net, t->npub, 32), memcpy(defer->guest, guest->card.pub, 32);
            defer->confirming = 1;
            return 0;
        }
        unsigned results = 0;
        if (guest->tried & ((1u << K_V4) | (1u << K_MAPPED))) results |= TRIED_UDP;
        if (guest->tried & (1u << K_TCP)) results |= TRIED_TCP;
        if (guest->tried & (1u << K_ANSWER)) results |= GOT_ANSWER;
        plain[n] = plain[n + 1] = 0, plain[n + 2] = (uint8_t)results;
        n += 3 + card_pack(&me, plain + n + 3);
        confirm_retry(guest, results);
    }
    rnd(b + HEAD, 24), confirm_key(k, t, guest);
    crypto_aead_lock(b + CONFIRM_HEAD, b + HEAD + 24, k, b + HEAD, b, HEAD, plain, (size_t)n);
    crypto_wipe(k, sizeof k);
    code_write(b, CONFIRM_HEAD + n, out);
    return 0;
}
static const char *confirm_join(const uint8_t *b, int len, struct net *only)
{
    int n = len - CONFIRM_HEAD;
    if (n <= 6) return "code";
    uint8_t plain[BLOB_MAX], k[32];
    for (int i = 0; i < MAX_NETS; i++) {
        struct net *t = &nets[i];
        if ((only && t != only) || !t->used || t->state != N_JOIN || t->mine) continue;
        struct peer *owner = by_pub(t->owner);
        if (!owner) continue;
        confirm_key(k, t, owner);
        int bad = crypto_aead_unlock(plain, b + HEAD + 24, k, b + HEAD, b, HEAD, b + CONFIRM_HEAD, (size_t)n);
        crypto_wipe(k, sizeof k);
        if (bad) continue;
        int64_t age = wall() / 1000 - get32(plain);
        if (age < -300 || age > 900) return "expired";
        int rn = (plain[4] << 8) | plain[5], at = 6 + rn, count = 0;
        if (n - at < 2) return "code";
        /* Validate everything before changing the pending request. */
        struct net list = {0};
        memcpy(list.npub, t->npub, 32);
        if (roster_read(&list, plain + 6, rn) || list.ver <= t->ver ||
            memcmp(list.owner, t->owner, 32) || member(&list, pub) <= 0) return "code";
        struct card contacts[CONTACTS];
        int direct = !plain[at] && !plain[at + 1];
        unsigned results = 0;
        if (direct) {
            if (n - at <= 3 || n - at > 3 + CARD_MAX) return "code";
            results = plain[at + 2];
            if ((results & ~(TRIED_UDP | TRIED_TCP | GOT_ANSWER)) ||
                card_unpack(&contacts[0], plain + at + 3, n - at - 3) ||
                memcmp(contacts[0].pub, t->owner, 32)) return "code";
            count = !!contacts[0].n, at = n; /* no current address: keep those from the invitation */
        }
        while (at < n) {
            if (n - at < 2 || count == CONTACTS) return "code";
            int size = (plain[at] << 8) | plain[at + 1];
            at += 2;
            struct card *c = &contacts[count++];
            if (size > n - at || size > CARD_SIGNED || card_proved(c, plain + at, size) ||
                !c->n || member(&list, c->pub) <= 0 || !memcmp(c->pub, pub, 32)) return "code";
            at += size;
        }
        on_roster(owner, plain + 6, rn);
        if (t->state != N_MEMBER) return "code";
        for (int j = 0; j < count; j++) {
            struct peer *p = by_pub(contacts[j].pub);
            if (p) card_news(p, &contacts[j], owner);
        }
        owner->bye = 0, owner->next_bridge = 0;
        if (direct) confirm_retry(owner, results);
        save_state();
        return 0;
    }
    return "wrong_confirm";
}

/* ---- before the yes ---- */
/* Whoever asks to get in has no tunnel to this PC, and gets none before the
 * yes. Only these small messages pass, sealed with the key of the invitation:
 *   3  the request, as in the reply code, from the new member
 *   4  it arrived; and which parts of the photo are missing, from the owner
 *   5  one part of the photo
 * magic 4, type and zeros 4, id of the network 8, code 32, nonce 24, mac 16 */
#define KNOCK_HEAD 88
static void knock_key(const uint8_t k[32], int type, uint8_t o[32])
{
    uint8_t t = (uint8_t)type;
    crypto_blake2b_keyed(o, 32, k, 32, &t, 1);
}
static int knock(const struct net *t, const uint8_t tag[32], const uint8_t k[32], int type, const void *d, int n, uint8_t *o)
{
    uint8_t q[32];
    memcpy(o, (uint8_t[8]){MAGIC >> 24, MAGIC >> 16 & 255, MAGIC >> 8 & 255, MAGIC & 255, (uint8_t)type}, 8);
    memcpy(o + 8, t->id, 8), memcpy(o + 16, tag, 32), rnd(o + 48, 24);
    knock_key(k, type, q);
    crypto_aead_lock(o + KNOCK_HEAD, o + 72, q, o + 48, o, 48, d, (size_t)n);
    crypto_wipe(q, 32);
    return KNOCK_HEAD + n;
}
static int knock_open(const uint8_t k[32], const uint8_t *b, int n, void *d)
{
    uint8_t q[32];
    knock_key(k, b[4], q);
    int bad = crypto_aead_unlock(d, b + 72, q, b + 48, b, 48, b + KNOCK_HEAD, (size_t)(n - KNOCK_HEAD));
    crypto_wipe(q, 32);
    return bad ? -1 : 0;
}
static void ask_clear(struct ask *k) { gate_hold(&k->gate, 0), free(k->photo), crypto_wipe(k, sizeof *k); }
static struct ask *ask_of(struct net *t, const uint8_t who[32])
{
    for (int i = 0; i < MAX_ASK; i++) if (t->ask[i].used && !memcmp(t->ask[i].card.pub, who, 32)) return &t->ask[i];
    return 0;
}
static const struct photo *ask_photo(const struct ask *k)
{
    const struct peer *p = by_pub(k->card.pub); /* it may be in another network of mine */
    return k->photo && !k->missing ? k->photo : p && p->photo && !p->missing ? p->photo : 0;
}
/* It arrived. Before any packet of this guest came, this goes to all the
 * addresses it told: that opens the router here, so that its next request gets in. */
static void ask_answer(struct net *t, struct ask *k)
{
    uint8_t d[20] = {0}, b[1 + KNOCK_HEAD + sizeof d] = {'K'};
    struct peer *p = by_pub(k->card.pub);
    k->wanted = 0;
    if (k->photo && k->tries < 60) {
        for (int i = 0, left = 8; i < PHOTO_PARTS && left; i++) if (k->missing >> i & 1) k->wanted |= 1u << i, left--;
        memcpy(d, k->photo->id, 16);
    }
    put32(d + 16, k->wanted);
    int n = knock(t, k->tag, k->key, 4, d, sizeof d, b + 1);
    k->tries++, k->next = now + (k->from.port ? 400 : 500);
    if (p && p->state == S_UP) ctl_send(p, b, (size_t)n + 1);
    if (k->from.port) {
        raw_send(&k->from, b + 1, (size_t)n);
        return;
    }
    struct peer x = {.card = k->card};
    for (int i = 0; i < x.card.n; i++)
        if (x.card.c[i].kind != K_LAN || same_home(&x)) raw_send(&x.card.c[i].e, b + 1, (size_t)n);
}
static int64_t ask_tick(struct net *t)
{
    int64_t next = now + 3600000;
    for (int i = 0; i < MAX_ASK && t->state != N_PAUSED; i++) {
        struct ask *k = &t->ask[i];
        if (k->used && k->gate) {
            if (now - k->gate_at > 40000) gate_hold(&k->gate, 0); /* it does not ask any more */
            else if (k->gate_at + 40001 < next) next = k->gate_at + 40001;
        }
        /* until it is heard, for two minutes; and while its photo is on the way */
        if (!k->used || k->refused || (k->from.port ? !k->missing || k->tries >= 60 : k->tries >= 240)) continue;
        if (now >= k->next) ask_answer(t, k);
        if (k->next < next) next = k->next;
    }
    return next;
}
/* somebody with an invitation wants in: remembered until the owner decides */
static struct ask *ask_put(struct net *t, const struct card *c, const uint8_t face[16], const uint8_t k[32], const uint8_t tag[32], const struct ep *from)
{
    struct ask *a = ask_of(t, c->pub);
    for (int i = 0; i < MAX_ASK && !a; i++) if (!t->ask[i].used) a = &t->ask[i];
    for (int i = 0; i < MAX_ASK && !a; i++) if (t->ask[i].refused) a = &t->ask[i], ask_clear(a);
    if (!a) return 0;
    if (!a->used || strcmp(a->card.name, c->name)) dirty = 1;
    a->used = 1, a->card = *c;
    memcpy(a->key, k, 32), memcpy(a->tag, tag, 32);
    if (from) {
        if (!a->from.port) a->tries = 0;
        a->from = *from;
    }
    if (a->photo ? memcmp(a->photo->id, face, 16) : memcmp(face, no_photo, 16)) {
        free(a->photo), a->photo = 0, a->missing = 0, a->tries = 0, dirty = 1;
        if (memcmp(face, no_photo, 16) && (a->photo = calloc(1, sizeof *a->photo))) memcpy(a->photo->id, face, 16), a->missing = PHOTO_ALL;
    }
    return a;
}
static const char *admit(struct net *t, const struct card *c, const struct ep *from)
{
    uint8_t id[4], mac[6], mid[4];
    uint32_t ip, under, mip;
    if (!memcmp(c->pub, pub, 32)) return "own";
    if (member(t, c->pub) < 0) {
        if (t->n >= MAX_MEMBERS) return "full";
        derive(c->pub, id, &ip, &under, mac);
        for (int i = 0; i < t->n; i++) {
            derive(t->m[i], mid, &mip, &under, mac);
            if (mip == ip || !memcmp(mid, id, 4)) return "clash";
        }
        memcpy(t->m[t->n++], c->pub, 32);
        roster_sign(t);
    }
    struct photo *face = 0;
    struct ask *k = ask_of(t, c->pub);
    if (k) {
        if (!k->missing) face = k->photo, k->photo = 0;
        ask_clear(k);
    }
    peers_sync();
    struct peer *p = by_pub(c->pub);
    if (p && !p->photo && face) p->photo = face, face = 0; /* seen already, no need to ask again */
    free(face);
    if (!p) return "clash";
    if (!card_news(p, c, 0) && is_on && p->state != S_UP) search(p, 120000);
    anew(p);
    if (from) cand_add(p, K_SEEN, from);
    tell_roster(t, 0);
    save_state();
    return 0;
}
/* deaf: it already asks through the router, and still did not hear the answer */
static void on_ask(const uint8_t *b, int n, const struct ep *from, int deaf)
{
    struct card c;
    uint8_t face[16], key_[32];
    for (int i = 0; i < MAX_NETS; i++) {
        struct net *t = &nets[i];
        if (!t->used || !t->mine || t->state == N_PAUSED || unseal(t, &c, face, key_, b, n) || !memcmp(c.pub, pub, 32)) continue;
        if (member(t, c.pub) >= 0) { /* already accepted: only its addresses matter */
            struct peer *p = by_pub(c.pub);
            if (p && !card_news(p, &c, 0) && p->state == S_SEARCH && now > p->burst) search(p, 30000);
            if (p && from) cand_add(p, K_SEEN, from);
            if (p && !from) send_roster(p, t); /* asks through the tunnel: the list got lost */
            return;
        }
        int known = ask_of(t, c.pub) != 0;
        struct ask *k = ask_put(t, &c, face, key_, b + 8, from);
        if (!k) return;
        if (from && at_home(ip_of(from)) && (deaf || k->gate)) gate_hold(&k->gate, ip_of(from)), k->gate_at = now;
        ask_answer(t, k);
        if (known) return;
        char l[120];
        snprintf(l, sizeof l, "ask %s\n", c.name);
        clients_event(l);
        return;
    }
}
/* the owner has my request, and may want to see who I am */
static void on_heard(const uint8_t *b, int n, const struct ep *from)
{
    uint8_t d[20], k[32], o[17 + PHOTO_PART], m[KNOCK_HEAD + sizeof o];
    if (n != KNOCK_HEAD + (int)sizeof d) return;
    for (int i = 0; i < MAX_NETS; i++) {
        struct net *t = &nets[i];
        if (!t->used || t->state != N_JOIN || !t->tagged || memcmp(t->id, b + 8, 8) || memcmp(t->tag, b + 16, 32)) continue;
        seal_key(t->secret, t, k);
        if (knock_open(k, b, n, d)) continue;
        if (!t->heard) t->heard = 1, dirty = 1;
        if (!from) return;
        struct peer *p = by_pub(t->owner);
        int nc = p ? p->nc : 0;
        if (p) cand_add(p, K_SEEN, from);
        if (p && p->nc != nc) t->next_ask = now; /* a way that was not known: ask there too */
        uint32_t want = get32(d + 16);
        if (!mine_photo || memcmp(mine_photo->id, d, 16)) return;
        for (int j = 0; j < PHOTO_PARTS && t->faces > 0; j++) if (want >> j & 1) {
            memcpy(o, mine_photo->id, 16), o[16] = (uint8_t)j, memcpy(o + 17, mine_photo->rgb + PHOTO_PART * j, PHOTO_PART);
            raw_send(from, m, (size_t)knock(t, t->tag, k, 5, o, sizeof o, m)), t->faces--;
        }
        return;
    }
}
static void on_face(const uint8_t *b, int n)
{
    uint8_t d[17 + PHOTO_PART];
    if (n != KNOCK_HEAD + (int)sizeof d) return;
    for (int i = 0; i < MAX_NETS; i++) for (int j = 0; j < MAX_ASK; j++) {
        struct net *t = &nets[i];
        struct ask *k = &t->ask[j];
        if (!t->used || !t->mine || !k->used || memcmp(t->id, b + 8, 8) || memcmp(k->tag, b + 16, 32) || knock_open(k->key, b, n, d)) continue;
        if (!k->photo || d[16] >= PHOTO_PARTS || !(k->missing >> d[16] & 1) || memcmp(k->photo->id, d, 16)) return;
        memcpy(k->photo->rgb + PHOTO_PART * d[16], d + 17, PHOTO_PART);
        k->missing &= ~(1u << d[16]);
        if (!k->missing) {
            photo_id(k->photo);
            if (memcmp(k->photo->id, d, 16)) free(k->photo), k->photo = 0; /* not what was announced */
            dirty = 1;
        } else if (!(k->missing & k->wanted)) ask_answer(t, k); /* the next ones */
        return;
    }
}
static void on_knock(const uint8_t *b, int n, const struct ep *from)
{
    if (b[4] == 3) on_ask(b + 8, n - 8, from, b[5]);
    else if (b[4] == 4) on_heard(b, n, from);
    else on_face(b, n);
}
/* Waiting to be let in: when the port of the owner is reachable the request
 * gets there by itself, otherwise the reply code does the job. */
static int64_t join_tick(struct net *t)
{
    struct peer *p = by_pub(t->owner);
    if (now < t->next_ask || !p) return p ? t->next_ask : now + 3600000;
    t->next_ask = now + (now - t->since < 300000 ? 2000 : 15000);
    uint8_t b[8 + SEAL_MAX] = {MAGIC >> 24, MAGIC >> 16 & 255, MAGIC >> 8 & 255, MAGIC & 255, 3};
    b[5] = p->gate && !t->heard;
    int n = seal(t, b + 8);
    if (p->state == S_UP) {
        b[7] = 'J', ctl_send(p, b + 7, (size_t)n + 1);
    } else for (int i = 0; i < p->nc; i++) if (p->cand[i].kind != K_LAN || same_home(p)) {
        int64_t at = turn_of(p, p->cand[i].kind, &p->cand[i].e);
        if (now >= at) raw_send(&p->cand[i].e, b, (size_t)n + 8);
        else if (at < t->next_ask) t->next_ask = at;
    }
    return t->next_ask;
}
static struct net *net_slot(void)
{
    for (int i = 0; i < MAX_NETS; i++) if (!nets[i].used) return memset(&nets[i], 0, sizeof nets[i]), &nets[i];
    return 0;
}
static const char *net_create(const char *name)
{
    struct net *t = net_slot();
    uint8_t seed[32];
    if (!t) return "full";
    snprintf(t->name, sizeof t->name, "%.32s", name);
    name_clean(t->name);
    if (!*t->name) return "name";
    rnd(seed, 32), rnd(t->secret, 16);
    crypto_eddsa_key_pair(t->nsec, t->npub, seed);
    t->used = t->mine = 1, t->state = N_MEMBER, t->n = 1;
    memcpy(t->m[0], pub, 32), memcpy(t->owner, pub, 32);
    net_ids(t), roster_sign(t), save_state();
    return 0;
}
/* An invitation to join, or the reply of somebody I invited. A reply lets
 * nobody in: it puts the person in front of the owner, who says yes or no. */
static const char *paste(const char *text)
{
    uint8_t b[BLOB_MAX], o[BLOB_MAX], face[16], k[32];
    struct card c;
    int n;
    const char *err = code_open(b, text, &n);
    if (err) return err;
    if (b[0] == C_CONFIRM) return confirm_join(b, n, 0);
    if (n > HEAD + SEAL_MAX) return "code";
    if (b[0] == C_CODE) return "is_code";
    if (b[0] == C_REPLY) {
        int mine = 0;
        const uint8_t *s = b + HEAD;
        for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && n > HEAD + 8 && !memcmp(nets[i].id, s, 8)) {
            struct net *t = &nets[i];
            if (!t->mine) return "own_reply";
            if (t->state == N_PAUSED) return "paused";
            mine = 1;
            if (unseal(t, &c, face, k, s, n - HEAD)) continue;
            if (!memcmp(c.pub, pub, 32)) return "own";
            if (member(t, c.pub) >= 0) return admit(t, &c, 0);
            struct ask *a = ask_put(t, &c, face, k, s + 8, 0);
            if (!a) return "full";
            a->refused = 0, a->tries = 0, a->next = now;
            return 0;
        }
        return mine ? "old" : "other";
    }
    if (n <= INVITE_HEAD || invite_key(k, once, b + HEAD, b + HEAD, once_pub) ||
        crypto_aead_unlock(o, b + HEAD + 32, k, no_nonce, b, HEAD + 32, b + INVITE_HEAD, (size_t)(n - INVITE_HEAD))) return "other_code";
    n -= INVITE_HEAD;
    if (n < 50) return "code";
    int nl = o[48];
    if (nl > NAME_MAX_LEN || n <= 49 + nl || card_unpack(&c, o + 49 + nl, n - 49 - nl)) return "code";
    struct net *t = net_by_key(o);
    if (t && t->mine) return "own";
    if (t && t->state == N_MEMBER) { /* then what is new in it is where its owner is now */
        struct peer *owner = memcmp(c.pub, t->owner, 32) ? 0 : by_pub(c.pub);
        if (!owner || !is_on || owner->state == S_UP) return "already";
        anew(owner), owner->bye = 0;
        if (!card_news(owner, &c, 0)) search(owner, 120000);
        return 0;
    }
    if (t && t->state == N_PAUSED) return "paused";
    if (!memcmp(c.pub, pub, 32)) return "own";
    uint8_t id[4], mac[6];
    uint32_t ip, under;
    derive(c.pub, id, &ip, &under, mac);
    if (ip == my_ip || !memcmp(id, my_id, 4)) return "clash";
    if (!t && !(t = net_slot())) return "full";
    memset(t, 0, sizeof *t);
    memcpy(t->npub, o, 32), memcpy(t->secret, o + 32, 16);
    memcpy(t->name, o + 49, (size_t)nl), name_clean(t->name);
    memcpy(t->owner, c.pub, 32);
    t->used = 1, t->state = N_JOIN, t->since = now, t->faces = 8 * PHOTO_PARTS;
    t->tagged = 1, memcpy(t->tag, once_pub, 32);
    net_ids(t), peers_sync();
    struct peer *p = by_pub(c.pub);
    if (!p) return t->used = 0, "clash";
    anew(p);
    if (!card_news(p, &c, 0) && is_on && p->state != S_UP) search(p, 120000);
    save_state();
    return 0;
}
static void net_leave(struct net *t)
{
    if (t->mine) { /* the network ends: a list with nobody else in it */
        struct net old = *t;
        t->n = 1, roster_sign(t);
        for (int i = 0; i < MAX_PEERS; i++)
            if (peers[i].used && peers[i].state == S_UP && member(&old, peers[i].card.pub) >= 0) send_roster(&peers[i], t);
        usleep(30000);
        crypto_wipe(old.nsec, 64);
    } else {
        uint8_t b[33] = {'L'};
        struct peer *p = by_pub(t->owner);
        memcpy(b + 1, t->npub, 32);
        if (p && t->state == N_MEMBER) ctl_send(p, b, 33), usleep(30000);
    }
    free(t->part);
    for (int i = 0; i < MAX_ASK; i++) ask_clear(&t->ask[i]);
    crypto_wipe(t, sizeof *t);
    peers_sync(), save_state();
}
static struct net *loaded;
static void load_net(const char *l)
{
    struct net *t = loaded = net_slot();
    if (!t) return;
    t->state = atoi(l), l += strcspn(l, " ");
    if (unhex(&l, t->npub, 32) != 32 || unhex(&l, t->secret, 16) != 16 || unhex(&l, t->owner, 32) != 32) return;
    t->mine = unhex(&l, t->nsec, 64) == 64;
    while (*l == ' ') l++;
    snprintf(t->name, sizeof t->name, "%.32s", l), name_clean(t->name);
    t->used = 1, t->since = now, t->faces = 8 * PHOTO_PARTS;
    net_ids(t);
}
static void load_paused(void)
{
    if (loaded && loaded->used && loaded->state == N_MEMBER) loaded->state = N_PAUSED;
}
static void load_mute(void) { if (loaded) loaded->mute = 1; }
static void load_guest(const char *l)
{
    if (loaded && loaded->used && unhex(&l, loaded->tag, 32) == 32) loaded->tagged = 1;
}
static void load_roster(const char *l)
{
    uint8_t b[ROSTER_MAX];
    int n = unhex(&l, b, sizeof b);
    struct net *t = n > 37 ? net_by_key(b + 1) : 0;
    if (t && roster_read(t, b, n)) say("%s: the saved list of members is damaged", t->name), t->n = 0;
    if (t && t->state == N_OUT) t->n = 0;
}
static void load_card(const char *l)
{
    static int synced;
    uint8_t b[CARD_MAX];
    struct card c;
    if (!synced++) peers_sync();
    if (card_unpack(&c, b, unhex(&l, b, sizeof b))) return;
    c.signed_ = unhex(&l, c.sig, 64) == 64; /* before 0.28.0 there was none */
    struct peer *p = by_pub(c.pub);
    if (p) p->card = c, cands_from_card(p);
    else if (only_paused(c.pub)) spare_put(&c);
}

static int card_same(const struct card *a, const struct card *b)
{
    if (a->flags != b->flags || a->port != b->port || a->tcp != b->tcp || a->n != b->n || strcmp(a->name, b->name)) return 0;
    for (int i = 0; i < a->n; i++) if (a->c[i].kind != b->c[i].kind || !ep_eq(&a->c[i].e, &b->c[i].e)) return 0;
    return 1;
}
/* The friend says which Elo it has: text from somebody else, so only digits
 * and dots get in. */
static void on_version(struct peer *p, const uint8_t *b, int n)
{
    char v[sizeof p->ver] = "";
    if (n < 2 || n > (int)sizeof v) return;
    for (int i = 1; i < n; i++) {
        if (!isdigit(b[i]) && b[i] != '.') return;
        v[i - 1] = (char)b[i];
    }
    if (!strcmp(p->ver, v) && p->in6 == (b[0] == '6')) return;
    strcpy(p->ver, v), p->in6 = b[0] == '6', dirty = 1;
}
static int on_echo(const uint8_t token[8]);
/* a message of the friend with this address inside the tunnel */
static void ctl_in(uint32_t under, uint8_t *b, int n)
{
    struct peer *p = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].under == under) p = &peers[i];
    if (!p || n < 1) return;
    if (b[0] == 'T') voice_receive(p, b, n);
    else if (b[0] == 'G') group_in(p, b, n);
    else if (b[0] == 'Q' || b[0] == 'q') plug_in(p, b, n);
    else if (b[0] == 'E' && n == 9) {
        b[0] = 'R', ctl_send(p, b, 9);
    } else if (b[0] == 'C' || b[0] == 'c') {
        chat_in(p->id, p->card.name, b, n);
    } else if (b[0] == 'A' || b[0] == 'a') {
        photo_in(p, b, n);
    } else if (b[0] == 'F' && n >= 2) {
        on_about(p, b + 1, n - 1);
    } else if (b[0] == 'X' && n > 8) {
        bridge_carry(p, b, n);
    } else if (b[0] == 'Y' && n > 8) {
        bridge_in(p, b, n);
    } else if (b[0] == 'W' && n == 5 + PROBE_LEN) {
        meet_pass(p, b, n);
    } else if (b[0] == 'w' && n == 5 + PROBE_LEN) {
        meet_in(p, b);
    } else if (b[0] == 'x' && n == 5) {
        struct peer *x = by_id(b + 1);
        if (x && x->bridge == (int)(p - peers) + 1) bridge_search(x);
    } else if (b[0] == 'V') {
        on_version(p, b + 1, n - 1);
    } else if (b[0] == 'R' && n == 9 && on_echo(b + 1)) {
        return; /* a ping somebody asked for */
    } else if (b[0] == 'R' && n == 9) {
        int64_t t;
        memcpy(&t, b + 1, 8);
        if (p->doubt && t >= p->doubt - PROOF) p->doubt = 0; /* asked after the change, and answered */
        t = mono() - t;
        if (t >= 0 && t < 10000 && p->ms != (int)t) p->ms = (int)t, dirty = 1;
    } else if (b[0] == 'H' || b[0] == 'M') { /* newest addresses, for now or for the next time */
        struct card c;
        struct peer *x = n < 1 + 64 + 12 + 32 ? 0 : by_pub(b + 1 + 64 + 12); /* the key is there: not worth checking the signature of who is no friend */
        if (x && (b[0] == 'H' ? x == p : x != p && together(p, x)) && !card_proved(&c, b + 1, n - 1)) card_news(x, &c, p);
    } else if (b[0] == 'N') {
        on_roster(p, b + 1, n - 1);
    } else if (b[0] == 'P') {
        on_roster_part(p, b + 1, n - 1);
    } else if (b[0] == 'J') {
        on_ask(b + 1, n - 1, 0, 0);
    } else if (b[0] == 'K' && n > KNOCK_HEAD && b[5] == 4) {
        on_heard(b + 1, n - 1, 0);
    } else if (b[0] == 'L' && n == 33) {
        struct net *t = net_by_key(b + 1);
        int at = t && t->mine ? member(t, p->card.pub) : -1;
        if (at > 0) expel(t, at);
    } else if (b[0] == 'B') {
        if (voice.peer == p) voice_end("lost", 0);
        p->bye = 1;
        group_peer_gone(p);
        chat_left(p->id);
        bridge_lost(p);
        tcp_close_peer(p);
        search(p, 0);
        p->burst = now, p->next_ping = now + 15000;
        /* the keys of this session die with the friend's Elo: kept here, they
         * would look like a connection when the friend comes back */
        nl_wg_peer_del(if_wg, p->card.pub);
        peer_wg(p);
        p->rx = p->tx = 0, p->w_ok = 0;
    }
}
#ifndef USER_NET
static void on_ctl(void)
{
    uint8_t b[2048];
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    ssize_t n;
    /* only from that port, which the Elo of the friend holds: another program over there cannot speak for it */
    for (int k = 0; k < 256 && (n = recvfrom(ctl, b, sizeof b, MSG_DONTWAIT, (void *)&a, &al)) > 0; k++) if (ntohs(a.sin_port) == CTL_PORT) ctl_in(ntohl(a.sin_addr.s_addr), b, (int)n);
}
#endif
static void clients_event(const char *line);
static void on_wg(const uint8_t k[32], const struct ep *e, int64_t hs, uint64_t rx, uint64_t tx)
{
    struct peer *p = by_pub(k);
    if (p) p->w_ep = *e, p->w_hs = hs, p->w_rx = rx, p->w_tx = tx, p->w_ok = 1;
}
/* are you there? The answer also says how long the way takes */
static void echo(struct peer *p)
{
    uint8_t e[9] = {'E'};
    int64_t t = mono();
    memcpy(e + 1, &t, 8);
    ctl_send(p, e, 9);
}
/* A friend came online: one notice, also when several come at once. None for
 * who was already there when this PC connected, got its Internet back or woke
 * up, and none for a friend that only lost the way for a moment. */
enum { ONLINE_QUIET = 60000, ONLINE_BACK = 120000, ONLINE_GATHER = 1500 };
static int64_t quiet_until, online_at;
/* only when every network with that friend is */
static int muted(const struct peer *p)
{
    int all = 0;
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && nets[i].state == N_MEMBER && member(&nets[i], p->card.pub) >= 0) {
        if (!nets[i].mute) return 0;
        all = 1;
    }
    return all;
}
static void friend_up(struct peer *p)
{
    int back = p->seen_up && now - p->seen_up < ONLINE_BACK;
    p->seen_up = now;
    if (back || now < quiet_until || muted(p)) return;
    p->news = 1;
    if (!online_at) online_at = now + ONLINE_GATHER;
}
static int64_t online_tick(void)
{
    static int had;
    static int64_t last;
    int has = is_on && (have4 || have6), n = 0, at = 0, some = 0;
    for (int i = 0; i < MAX_PEERS && !some; i++) some = peers[i].used;
    int64_t later = now + (is_on && some ? 30000 : 3600000);
    if (has && (!had || (some && now - last > 50000))) quiet_until = now + ONLINE_QUIET; /* so long without a turn: this PC slept */
    had = has, last = now;
    if (!online_at) return later;
    if (now < online_at) return online_at;
    online_at = 0;
    char l[320], names[160] = "";
    const struct peer *one = 0;
    const struct net *t = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].news) {
        peers[i].news = 0;
        if (!online(&peers[i])) continue;
        one = &peers[i];
        if (n++ < 3) at += snprintf(names + at, sizeof names - (size_t)at, "%s%s", at ? ", " : "", one->card.name);
    }
    if (!n) return later;
    if (n > 3) snprintf(names + at, sizeof names - (size_t)at, "…");
    for (int i = 0; n == 1 && !t && i < MAX_NETS; i++) if (nets[i].used && nets[i].state == N_MEMBER && !nets[i].mute && member(&nets[i], one->card.pub) >= 0) t = &nets[i];
    snprintf(l, sizeof l, "online %d %d %02x%02x%02x%02x\t%s\t%s\n", tell_online, n, one->id[0], one->id[1], one->id[2], one->id[3], names, t ? t->name : "");
    clients_event(l);
    return later;
}
static void way_lost(struct peer *p)
{
    if (p->alt) p->alt = 0, firewall();
    bridge_lost(p);
    tcp_close_peer(p);
    search(p, 120000);
    for (int i = 0; i < MAX_PEERS; i++) /* another friend may know where it is now */
        if (peers[i].used && peers[i].state == S_UP && together(&peers[i], p)) ask_soon(&peers[i]);
}
static void wg_news(struct peer *p)
{
    const struct ep *e = &p->w_ep;
    int64_t hs = p->w_hs;
    uint64_t rx = p->w_rx, tx = p->w_tx;
    p->w_ok = 0;
    int64_t age = hs ? wall() / 1000 - hs : 1 << 30;
    if (rx != p->rx) p->rx_at = now;
    p->rx = rx, p->tx = tx;
    if (p->state == S_TRY) {
        if (rx > p->rx_set && age < 185) {
            int moved = p->moving;
            if (!moved) p->up_at = now;
            if (!p->gate) p->straight = 0; /* it works */
            p->state = S_UP, p->hello_at = now + 2000, dirty = 1, p->bye = p->moving = 0, p->had = !!p->bridge;
            p->retry_until = 0;
            if (!p->bridge) p->tried = 0;
            ports_off(p);
            if (p->kick) p->kick = 0, nl_wg_peer(if_wg, p->card.pub, 0, p->under, KEEPALIVE);
            say("%s: connected, %s%s", p->card.name, p->bridge ? "bridge " : p->over_tcp ? "TCP " : "", p->bridge ? peers[p->bridge - 1].card.name : eps(&p->cur));
            if (moved) return;
            sync_with(p), ask_soon(p), friend_up(p), plug_up(p);
        } else if (now - p->set_at > 12000) {
            for (int i = 0; i < p->nc; i++) if (ep_eq(&p->cand[i].e, &p->cur)) p->cand[i].bad = now + 30000;
            int64_t bad[MAX_CAND];
            for (int i = 0; i < p->nc; i++) bad[i] = p->cand[i].bad;
            if (p->alt) p->alt = 0, firewall();
            tcp_close_peer(p);
            search(p, 60000);
            for (int i = 0; i < p->nc; i++) p->cand[i].bad = bad[i];
        }
    } else if (p->state == S_UP) {
        p->seen_up = p->rx_at;
        if (e->port && !p->over_tcp && !ep_eq(e, &p->cur)) { /* WireGuard followed the friend */
            int home = !e->v6 && e->a[0] == 127;
            if (p->bridge && !home) say("%s: direct again, %s", p->card.name, eps(e)), tcp_close_peer(p), ports_off(p), p->quiet = now + 3000, p->had = 0, p->tried = 0;
            else if (home && !p->bridge) p->bridge = p->seen;
            p->cur = *e, p->cur_kind = K_ROAM, dirty = 1;
            /* the friend comes through the router: the straight way back may be shut */
            if (!p->bridge && at_home(ip_of(e)) && p->gate != ip_of(e)) p->doubt = now + PROOF, p->asked = 0;
        }
        /* Both sides count 25 seconds of silence again with every packet, so with
         * nothing to say it can be always the same one that speaks, and the
         * other hears nothing. An answer proves that the friend is there. */
        /* A bridge can stop while the tunnel to the friend in the middle goes
         * on: there the question comes sooner. */
        if (now - p->rx_at > (p->bridge ? 8000 : 30000)) echo(p);
        if (now - p->rx_at > (p->bridge ? 20000 : 70000)) {
            say("%s: connection lost", p->card.name);
            way_lost(p);
        }
    }
}

/* ---------------------------------------------------------- the search */
/* Many ports against guesses, and who does what. A side is fresh for ten minutes:
 * when it just lost the friend or opened Elo, when somebody asks for it, and when
 * its own address or port changed. The fresh one is most likely the one that
 * cannot be found, so it keeps its ports open all that time. Who waits for longer
 * guesses slowly, for days if it has to, and needs no clock for that.
 * The other way round, when the port of who waits is the new one, both have to act
 * in the same moment, and each one knows alone when that is:
 *   - in the first moment of a search: a friend that closes Elo and opens it
 *     again begins at about the same time as this side;
 *   - right after they met at a friend of both;
 *   - in the first half of each minute of the clock while fresh; and later of one
 *     minute in ten, for the versions before 0.25.3, which know nothing else;
 *   - for a short moment that belongs to these two.
 * 1: a short one now. 0: a long one now. Less than 0: how long until the next. */
enum { TURN_FIRST = 35000, TURN_OWN = 8000, TURN_EVERY = 120000 };
static int64_t window(const struct peer *p, int fresh, int64_t t)
{
    int v[3] = {0}, old = sscanf(p->ver, "%d.%d.%d", v, v + 1, v + 2) != 3 || v[0] * 1000000 + v[1] * 1000 + v[2] < 25003;
    int64_t gone = now - p->since, minute = fresh ? 60000 : 600000, own = TURN_EVERY * (gone < 3600000 ? 1 : gone < 86400000 ? 2 : 4);
    int64_t a = t % minute, b = (t + (get32(my_id) ^ get32(p->id)) % TURN_EVERY) % own;
    if (gone < TURN_FIRST || (p->met && now - p->met < 30000) || (a < 30000 && (fresh || old))) return 0;
    if (b < TURN_OWN) return 1;
    return (fresh || old) && a - minute > b - own ? a - minute : b - own;
}
static void spray(struct peer *p)
{
    struct ep t = {0};
    for (int i = 0; i < p->nc; i++) if (p->cand[i].kind == K_V4) t = p->cand[i].e;
    if (!t.port) return;
    p->tried |= 1u << K_GUESS;
    for (int i = 0; i < 2; i++) {
        uint16_t r;
        rnd(&r, 2);
        t.port = (uint16_t)(1024 + r % 64512);
        probe(p, 1, p->guess_id, V_RAW, 0, &t);
    }
}
/* With many friends away they take turns, a minute each: a router that changes
 * ports gives 256 of them for each friend, and any router keeps a list of who
 * was called. 0: this one now, else how long until it may be the turn of it. */
static int64_t ports_wait(const struct peer *p, int64_t t)
{
    int most = hard ? 3 : 8, before = 0, minute = (int)(t / 60000 % 100000000);
    if (away <= most) return 0;
    for (const struct peer *q = peers; q < p; q++) before += q->used && wants_path(q);
    /* fair also when only one minute in ten counts: then the tens go on, one by one */
    return before / most == (minute / 10 + minute % 10) % ((away + most - 1) / most) ? 0 : 60000 - t % 60000;
}
static void many_ports(struct peer *p)
{
    struct ep to[3];
    int n = 0;
    for (int i = 0; i < p->nc && n < 3; i++)
        if (p->cand[i].kind == K_V4 || p->cand[i].kind == K_MAPPED) to[n++] = p->cand[i].e;
    if (!n) return;
    for (int i = 0; i < NALT; i++) {
        if (pool_open && pool[i] >= 0) continue;
        struct sockaddr_in a = {.sin_family = AF_INET};
        if ((pool[i] = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) < 0) continue;
        bind(pool[i], (void *)&a, sizeof a);
        watch_fd(pool[i], T_ALT, 0, (unsigned)i);
    }
    pool_open = 1;
    p->tried |= 1u << K_GUESS;
    for (int i = 0; i < NALT; i++) if (pool[i] >= 0)
        for (int k = 0; k < n; k++) probe(p, 1, p->txid, V_ALT, pool[i], &to[k]);
}
static int64_t peer_tick(struct peer *p)
{
    int64_t next = now + 3600000;
#define SOON(t) do { if ((t) < next) next = (t); } while (0)
    int burst = now < p->burst;
    gate_tick(p);
    /* A friend that guessed for a while hears many of these ports at once, more
     * than it can remember, and then it goes on calling those that are closed.
     * So it hears the chosen one again, until it had the time to answer there. */
    if (p->state != S_SEARCH && p->alt && now < p->alt_until) {
        if (now >= p->next_alt) p->next_alt = now + 500, ping(p, &p->alt_ep);
        SOON(p->next_alt);
    }
    if (p->state == S_UP) {
        if (p->doubt) {
            if (now >= p->doubt) {
                say("%s: an address changed, looking for another way", p->card.name);
                way_lost(p);
                return now;
            }
            if (now - p->asked >= 500) p->asked = now, echo(p);
            SOON(p->asked + 500);
            SOON(p->doubt);
        }
        if (p->request_at || p->sending) {
            photo_tick(p);
            if (p->request_at) SOON(p->request_at);
            if (p->sending) SOON(p->send_at);
        }
        if (p->hello_at) {
            /* once more in case it got lost, then every 10 minutes; two that
             * have 0.7.0 only compare what they have */
            if (now >= p->hello_at) {
                if (!p->lists) sync_with(p);
                ask_soon(p), p->hello_at = now + 600000;
            }
            SOON(p->hello_at);
        }
        if (p->ask_at && now >= p->ask_at) about(p, ASK), p->ask_gap *= 2, p->ask_at = p->ask_gap < 60000 ? now + p->ask_gap : 0;
        if (p->ask_at) SOON(p->ask_at);
        if (p->bridge) goto look;
        if (!p->over_tcp || udp_dead || p->card.flags & F_NOUDP) return next;
        /* on TCP only because UDP was slow to open: look for a better path */
        if (now >= p->next_ping) {
            p->next_ping = now + 30000;
            for (int i = 0; i < p->nc; i++) ping(p, &p->cand[i].e);
        }
        if (p->first_ok) choose(p);
        SOON(p->next_ping);
        return next;
    }
    if (p->state == S_TRY) { /* wg_news decides */
        if (p->kick && now >= p->kick) wg_kick(p);
        if (p->kick) SOON(p->kick);
        return next;
    }
look:
    if (p->first_ok) {
        if (now - p->first_ok >= 350) {
            int64_t at = choose(p);
            if (p->state == S_TRY) return now;
            if (at) SOON(at);
        } else SOON(p->first_ok + 350);
    }
    if (now >= p->next_ping) {
        int one = same_home(p);
        /* Two manual retries can start seconds apart. Align their following
         * probes to the same half-second boundaries without waiting to start. */
        p->next_ping = now + (burst ? 500 : 15000);
        if (now < p->retry_until) p->next_ping -= wall() % 500;
        for (int i = 0; i < p->nc; i++) {
            if (p->cand[i].kind == K_LAN && !one) continue;
            int64_t at = turn_of(p, p->cand[i].kind, &p->cand[i].e);
            if (now < at) {
                if (at < p->next_ping) p->next_ping = at;
                continue;
            }
            ping(p, &p->cand[i].e);
            if (p->cand[i].e.v6 ? have6 : have4) p->tried |= 1u << (p->gate && p->gate == ip_of(&p->cand[i].e) ? K_GATE : p->cand[i].kind == K_OWN ? K_V4 : p->cand[i].kind);
            /* a NAT that counts ports up: the next ones are easy guesses */
            if (p->cand[i].kind == K_V4 && p->card.flags & F_HARD && p->card.delta && burst)
                for (int k = 1; k <= 16; k++) {
                    struct ep e = p->cand[i].e;
                    p->tried |= 1u << K_PREDICT;
                    e.port = (uint16_t)(e.port + p->card.delta * k);
                    if (e.port >= 1024) probe(p, 1, p->predict_id, V_RAW, 0, &e);
                }
        }
    }
    SOON(p->next_ping);
    int his = !!(p->card.flags & F_HARD), udp = !udp_dead && !(p->card.flags & F_NOUDP);
    int long_try = now - p->since < FRESH || burst || now < p->hope;
    int64_t rest = turn_of(p, K_V4, 0); /* from here on every plain way was tried */
    /* One hard NAT: that side opens many ports and the other guesses. No hard
     * NAT but no luck either: a router gave one side another port since the
     * codes were made, and the same trick finds it. It only works when the one
     * with the new port is the one that opens, and nobody knows who that is: so
     * both open and both guess. 100 guesses in a second find one of 256 ports in
     * 2.5 s on average, and four in a second in one minute. A router remembers each
     * of them for half a minute or more: the friends that are away share them. */
    int stale = !hard && !his;
    int64_t many_at = rest + (stale ? 5000 : 2500);
    if (hard && his) many_at = INT64_MAX;
    else if (now < many_at) SOON(many_at);
    if (ready && udp && now >= many_at) {
        int64_t w = window(p, long_try, wall());
        if (w < 0) SOON(now - w);
        if ((hard || stale) && (long_try || w >= 0)) {
            int64_t later = ports_wait(p, wall());
            if (!later) {
                if (now >= p->next_alt) p->next_alt = now + 15000, many_ports(p);
                p->ports_until = now + 20000; /* the clock of the friend may be behind this one */
            }
            SOON(later ? now + later : p->next_alt);
        }
        if (his || stale) { /* quickly in the moments that both know, and a few always */
            int64_t gap = w > 0 && long_try ? 20 : w == 0 ? (away < 3 ? 20 : 10 * away) * (long_try ? 1 : 2) :
                SLOW * (away < 3 ? 2 : away) * (now - p->since < 86400000 ? 1 : 2);
            if (now >= p->next_spray || p->next_spray > now + gap) p->next_spray = now + gap - now % gap, spray(p); /* for all friends in the same moment: this PC sleeps in between */
            SOON(p->next_spray);
        }
    }
    if (p->ports_until && now >= p->ports_until) ports_off(p);
    if (p->ports_until) SOON(p->ports_until);
    if (now < rest) SOON(rest);
    /* with one hard NAT the many ports get more time: they are the better way */
    int64_t tcp_at = p->since + (!udp || now < p->retry_until ? 0 : hard != his ? 20000 : 10000);
    if (tcp_at < rest) tcp_at = rest;
    if (now < tcp_at) SOON(tcp_at);
    if (ready && now >= tcp_at) {
        /* both call at the same moment; seldom while a relay works, so that UDP is the one that takes over */
        int64_t step = long_try && !(p->bridge && udp) ? 4000 : 60000;
        int64_t beat = now >= p->retry_until && p->met && now - p->met < 90000 ? now - p->met : wall();
        if (!p->next_tcp) p->next_tcp = now + step - beat % step;
        if (now >= p->next_tcp) {
            tcp_listen(1);
            tcp_dial(p);
            p->next_tcp = now + step - beat % step;
        }
        SOON(p->next_tcp);
    }
    if (ready && p->admitted) {
        if (now >= p->next_meet) meet_ask(p);
        SOON(p->next_meet);
    }
    /* A bridge takes the Internet of a friend: only after every direct way had
     * its time. The search for one goes on after. When it was needed a moment
     * ago, the plain ways are enough to know. */
    if (ready && p->state == S_SEARCH && p->admitted && !p->bye) {
        int64_t from = p->had ? rest + 1000 : tcp_at + 12000;
        if (from < now) from = now;
        if (p->next_bridge < from) p->next_bridge = from;
        if (now >= p->next_bridge) bridge_try(p), p->next_bridge = now + (long_try ? 1500 : 30000);
        SOON(p->next_bridge);
    }
    return next;
}

/* ------------------------------------------------------------ network up */
static void raw_in(const uint8_t *d, int n, const struct ep *from)
{
    if (n < 20) return;
    if (d[0] == MAGIC >> 24) on_probe(d, n, from, V_RAW, 0);
    else on_stun(d, n);
}
#ifdef USER_NET
static void on_tunnel(void)
{
    uint8_t b[ROSTER_MAX + 8];
    struct ep from;
    uint32_t under;
    int n, i, k; /* not all at once: a friend that never stops must not keep the others waiting */
    tun_heard();
    for (i = 0; i < 256 && (n = tun_raw(b, sizeof b, &from)) >= 0; i++) if (is_on) raw_in(b, n, &from);
    for (k = 0; k < 256 && (n = tun_ctl(b, sizeof b, &under)) >= 0; k++) if (is_on) ctl_in(under, b, n);
    if (i == 256 || k == 256) tun_again();
}
#else
static void open_raw(void)
{
    /* the kernel also gives us a copy of every UDP packet: this filter throws
     * away all but the probes and the STUN answers, before any copying */
#define F(v4) { \
        v4 ? (struct sock_filter)BPF_STMT(BPF_LDX | BPF_B | BPF_MSH, 0) : (struct sock_filter)BPF_STMT(BPF_LDX | BPF_W | BPF_IMM, 0), \
        BPF_STMT(BPF_LD | BPF_H | BPF_IND, 2), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, port, 0, 5), \
        BPF_STMT(BPF_LD | BPF_W | BPF_IND, 8), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, MAGIC, 2, 0), \
        BPF_STMT(BPF_LD | BPF_W | BPF_IND, 12), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, COOKIE, 0, 1), \
        BPF_STMT(BPF_RET | BPF_K, 2048), BPF_STMT(BPF_RET | BPF_K, 0)}
    struct sock_filter f4[] = F(1), f6[] = F(0);
    struct sock_fprog p4 = {9, f4}, p6 = {9, f6};
    int off = 6;
    raw4 = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
    raw6 = socket(AF_INET6, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
    if (raw4 >= 0) setsockopt(raw4, SOL_SOCKET, SO_ATTACH_FILTER, &p4, sizeof p4), watch_fd(raw4, T_RAW4, 0, 0);
    if (raw6 >= 0) {
        setsockopt(raw6, IPPROTO_IPV6, IPV6_CHECKSUM, &off, sizeof off);
        setsockopt(raw6, SOL_SOCKET, SO_ATTACH_FILTER, &p6, sizeof p6), watch_fd(raw6, T_RAW6, 0, 0);
    }
}
static void on_raw(int v6)
{
    uint8_t b[2048];
    struct sockaddr_storage s;
    for (int k = 0; k < 64; k++) {
        socklen_t sl = sizeof s;
        ssize_t n = recvfrom(v6 ? raw6 : raw4, b, sizeof b, MSG_DONTWAIT, (void *)&s, &sl);
        if (n <= 0) return;
        int h = v6 ? 0 : (b[0] & 15) * 4;
        struct ep from;
        if (n < h + 8 + 20 || ep_from_sa(&from, &s)) continue;
        from.port = (uint16_t)(b[h] << 8 | b[h + 1]);
        raw_in(b + h + 8, (int)n - h - 8, &from);
    }
}
#endif
static void peer_wg(struct peer *p)
{
    uint8_t psk[32];
    crypto_blake2b_keyed(psk, 32, p->kw, 32, (const uint8_t *)"elo wire 1", 10);
    nl_wg_peer_new(if_wg, p->card.pub, psk);
    crypto_wipe(psk, 32);
}
static void peer_kernel(struct peer *p, int add)
{
    static const uint8_t all[6];
    uint8_t a6[16];
    if (!is_on) return;
#ifndef USER_NET
    fw_old = 1;
#endif
    addr6(p->id, a6);
    if (add) {
        peer_wg(p);
        nl_neigh(if_net, p->ip, p->mac, 1);
        if (in6_on) nl_neigh6(if_net, a6, p->mac, 1);
        nl_fdb(if_net, p->mac, p->under, 1);
        nl_fdb(if_net, all, p->under, 1);
    } else {
        nl_wg_peer_del(if_wg, p->card.pub);
        nl_neigh(if_net, p->ip, p->mac, 0);
        if (in6_on) nl_neigh6(if_net, a6, p->mac, 0);
        nl_fdb(if_net, p->mac, p->under, 0);
        nl_fdb(if_net, all, p->under, 0);
    }
}
static void net_down(void)
{
    voice_end("lost", 'H');
    group_end(~0, "lost");
    int told = 0; /* also who is just connecting: over there it may already be up */
    for (int last = 0; last < 2; last++) { /* first who hears it over a bridge, while the bridge still listens */
        for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state != S_SEARCH && (peers[i].bridge == 0) == last) ctl_send(&peers[i], "B", 1), told |= 1 << last;
        if (is_on && told & 1 << last) usleep(20000);
        for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) relay_pump(&peers[i]);
    }
    if (is_on && told) usleep(60000); /* let the goodbye out */
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        struct peer *p = &peers[i];
        ports_off(p), tcp_close_peer(p), chat_left(p->id);
        p->state = S_SEARCH, p->alt = 0, p->rx = p->tx = 0, p->ms = -1, p->next_tcp = 0;
    }
    for (int i = 0; i < MAX_TCP; i++) tcp_close(i);
    tcp_listen(0);
    int *f[] = {&ctl, &raw4, &raw6, &tstun};
    for (int i = 0; i < 4; i++) if (*f[i] >= 0) close(*f[i]), *f[i] = -1;
    door_shut();
    gates_shut(), gate_clear();
    nl_link_del(IF_NET), nl_link_del(IF_WG);
#ifndef USER_NET
    nft("table inet elo\ndelete table inet elo\ntable ip elo4\ndelete table ip elo4\n");
#endif
    late_n = 0, late_bytes = 0;
    is_on = ready = in6_on = 0, have_card = 0, dirty = 1;
}
#ifdef _WIN32
static int64_t up_since;
static int card_tries;
#endif
static int net_up(void)
{
    int r;
    *run_error = 0;
#define TRY(what, x) if ((r = (x)) < 0) { snprintf(run_error, sizeof run_error, "%s: %s", what, sys_error(r)), text_clean(run_error, sizeof run_error - 1, 0); goto bad; }
    TRY("netlink", nl_open());
    gate_clear(); /* what a crash left */
    nl_link_del(IF_NET), nl_link_del(IF_WG);
    TRY("WireGuard", nl_link_wg(IF_WG));
    if_wg = nl_ifindex(IF_WG);
    for (int t = 0;; t++) {
        r = nl_wg_device(if_wg, key, port);
        if (!r) r = nl_link_up(IF_WG, WG_MTU);
        if (r != -EADDRINUSE || t == 20) break;
        port = (uint16_t)(port < 60000 ? port + (t < 5 ? 1 : 101) : 20000); /* somebody else has our port, or a whole range */
    }
    TRY("WireGuard port", r);
    TRY("address", nl_addr4(if_wg, my_under, 15, 0));
    TRY("VXLAN", nl_link_vxlan(IF_NET, my_under, my_mac, if_wg));
    if_net = nl_ifindex(IF_NET);
    /* the rules come before the network does */
    if (firewall()) {
        snprintf(run_error, sizeof run_error, "nftables: the firewall rules were refused");
        goto bad;
    }
    TRY("address", nl_addr4(if_net, my_ip, 16, 10u << 24 | 66u << 16 | 0xffff));
    TRY("network", nl_link_up(IF_NET, NET_MTU));
    /* a system with IPv6 turned off refuses this one, and goes on without it */
    uint8_t a6[16];
    addr6(my_id, a6);
    r = nl_addr6(if_net, a6, 64);
    in6_on = !r;
    if (r) say("no IPv6 inside the network: %s", sys_error(r));
    is_on = 1;
#ifdef _WIN32
    up_since = mono();
#endif
#ifdef USER_NET
    watch_fd(tun_news(), T_TUNNEL, 0, 0);
#else
    ctl = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(CTL_PORT), .sin_addr.s_addr = htonl(my_under)};
    if (ctl < 0 || setsockopt(ctl, SOL_SOCKET, SO_BINDTODEVICE, IF_WG, sizeof IF_WG) || bind(ctl, (void *)&a, sizeof a)) {
        snprintf(run_error, sizeof run_error, "control socket: %s", strerror(errno));
        goto bad;
    }
    int big = 2 << 20; /* in a large network everybody talks at once */
    if (setsockopt(ctl, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(ctl, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    watch_fd(ctl, T_CTL, 0, 0);
    open_raw();
    if (raw4 < 0 && raw6 < 0) {
        snprintf(run_error, sizeof run_error, "raw socket: %s", strerror(errno));
        goto bad;
    }
#endif
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) peer_kernel(&peers[i], 1), anew(&peers[i]); /* the ways have their turns again */
#ifndef USER_NET
    fw_old = 0; /* all of them were there when the rules were made */
#endif
    refresh();
    say("network up: %s, UDP port %d", ip4s(my_ip), port);
    return 0;
bad:
    say("%s", run_error);
    net_down();
    return -1;
}
static int net_start(void)
{
    if (*must && now >= must_at) return -1; /* a newer version is out */
    int r = net_up();
#ifdef _WIN32
    /* Windows may still be taking the card of before away, and the new one goes with it: then it is not to be found */
    for (int i = 0; r < 0 && !strncmp(run_error, "network: ", 9) && i < 3; i++) say("the network card, once more"), usleep(700000), r = net_up();
#endif
    return r;
}
static int peer_new(const uint8_t k[32], int admitted)
{
    struct peer n = {.used = 1, .admitted = admitted, .relay = -1, .tc = -1, .ms = -1, .since = now, .begun = now}, *p;
    uint8_t shared[32], with[42] = "elo pass 1";
    static const uint8_t zero[32];
    memcpy(n.card.pub, k, 32);
    derive(k, n.id, &n.ip, &n.under, n.mac);
    crypto_x25519(shared, key, k);
    if (!crypto_verify32(shared, zero)) return -1;
    crypto_blake2b_keyed(n.kp, 32, shared, 32, (const uint8_t *)"elo probe 1", 11);
    memcpy(with + 10, pass, 32), crypto_blake2b_keyed(n.kw, 32, shared, 32, with, sizeof with);
    crypto_wipe(shared, 32), crypto_wipe(with, sizeof with);
    int clash = n.ip == my_ip || !memcmp(n.id, my_id, 4);
    for (int i = 0; i < MAX_PEERS; i++)
        if (peers[i].used && (peers[i].ip == n.ip || !memcmp(peers[i].id, n.id, 4))) clash = 1;
    if (clash) {
        say("a member has the address of another one: %s", ip4s(n.ip));
        return -1;
    }
    for (int i = 0; i < MAX_PEERS; i++) if (!peers[i].used) {
        peers[i] = n, p = &peers[i];
        if (spare_take(k, &p->card)) cands_from_card(p);
        rnd(p->txid, 8), rnd(p->predict_id, 8), rnd(p->guess_id, 8);
        if (is_on) peer_kernel(p, 1), search(p, 120000);
        return 0;
    }
    return -1;
}

/* ------------------------------------------------------------- clients */
static void jstr(char *b, size_t cap, size_t *n, const char *s)
{
    for (; *s && *n + 3 < cap; s++) {
        if (*s == '"' || *s == '\\') b[(*n)++] = '\\';
        b[(*n)++] = *s;
    }
    b[*n] = 0;
}
static const char *hint(const struct peer *p)
{
    if (online(p)) return "";
    if (!ready) return "starting";
    if (!have4 && !have6) return "offline";
    if (p->apart && now - p->apart_at < APART) return p->apart == A_OLD ? "old_elo" : p->apart == A_NEW && looks < 4 ? "new_elo" : "other_elo"; /* looks: the sites say again and again that there is none */
    if (p->bye) return "left";
    /* Who was not heard is offline, as far as anybody here can know. For who was,
     * every way gets its time first: with one hard NAT a relay comes after 32 s. */
    int64_t t = now - p->begun;
    int heard = there(p), v6 = 0;
    if (t < 30000 || (p->state == S_TRY && (t < 45000 || !heard))) return "connecting";
    for (int i = 0; i < p->card.n; i++) if (p->card.c[i].kind == K_V6) v6 = have6;
    int shut = !v6 && (udp_dead || p->card.flags & F_NOUDP);
    if (!v6 && !shut && hard && p->card.flags & F_HARD) return "both_hard";
    if (heard) return t < 45000 ? "connecting" : "no_way";
    return shut ? "blocked" : "waiting";
}
/* Only the confirmed path belongs in Properties. In particular, cur is a
 * loopback socket for TCP and a relay, and may be a trial while moving. */
struct path_info {
    const char *method;
    uint16_t local, remote, observed;
    const char *mapping;
};
static struct path_info path_info(const struct peer *p)
{
    struct path_info r = {.method = "", .mapping = ""};
    if (p->state == S_TRY && p->moving) r.method = "checking";
    if (p->state != S_UP) return r;
    if (p->bridge) {
        r.method = "relay";
        return r;
    }
    if (p->over_tcp) {
        if (p->tc < 0) return r;
        const struct tconn *t = &tcps[p->tc];
        struct sockaddr_storage a;
        socklen_t n = sizeof a;
        struct ep e;
        if (!getpeername(t->fd, (void *)&a, &n) && !ep_from_sa(&e, &a)) r.remote = e.port;
        n = sizeof a;
        if (!getsockname(t->fd, (void *)&a, &n) && !ep_from_sa(&e, &a)) r.local = e.port;
        r.method = t->dialed ? "tcp-out" : "tcp-in";
        return r;
    }
    const struct ep *e = &p->w_ep;
    if (!e->port || (!e->v6 && e->a[0] == 127)) return r;
    int kind = ep_eq(e, &p->cur) ? p->cur_kind : K_ROAM;
    r.local = port, r.remote = e->port;
#ifdef USER_NET
    if (e->via == VIA_IKE) r.local = 500;
    if (p->alt && e->via == VIA_ALT + p->alt_at) r.local = p->alt;
#else
    if (p->alt && ep_eq(e, &p->alt_ep)) r.local = p->alt;
#endif
    if (e->v6) r.method = r.local == 500 || r.remote == 500 ? "ipv6-500" : "ipv6";
    else if (!ep_public(e)) r.method = p->gate == ip_of(e) ? "router" : "lan";
    else {
        r.method = p->alt && r.local == p->alt ? "multi" :
            kind == K_MAPPED ? "mapped" : kind == K_PREDICT ? "predict" :
            kind == K_GUESS ? "guess" : kind == K_ROAM ? "roam" : kind == K_SEEN ? "seen" : "punch";
        /* A router mapping can coincide with the port discovered by STUN.
         * Only mention it if the friend actually saw us there. */
        if (kind != K_ROAM && !p->outside.v6) {
            r.observed = p->outside.port;
            if (mapped.port && ep_eq(&mapped, &p->outside)) r.mapping = map_how;
        }
    }
    return r;
}
static char *status(void)
{
    static char *b;
    size_t cap = 8192, n = 0;
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used) cap += 4600 + (size_t)nets[i].n * 12;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) cap += 1024;
    char *more = realloc(b, cap);
    if (!more) return "{}\n";
    b = more;
    ADD("{\"version\":\"" ELO_VERSION "\",\"official\":%s,\"must\":\"%s\",\"closes\":%lld,\"on\":%s,\"ready\":%s,\"error\":\"", official() ? "true" : "false",
        must, *must && is_on && must_at > now ? (long long)(must_at - now + 999) / 1000 : 0LL, is_on ? "true" : "false", ready ? "true" : "false");
    jstr(b, cap, &n, run_error);
    ADD("\",\"name\":\"");
    jstr(b, cap, &n, my_name);
    ADD("\",\"photo\":\"%s", mine_photo ? mine_photo->hex : "");
    char code[CODE_MAX];
    guest_code(code);
    ADD("\",\"code\":\"%s", code);
    ADD("\",\"ip6\":\"%s", in6_on ? ip6s(my_id) : "");
    int carrying = 0; /* friends that talk through this PC; a silent one says something every 25 s */
    for (int i = 0; i < MAX_PEERS; i++) carrying += peers[i].used && peers[i].carry_at && now - peers[i].carry_at < 40000;
    ADD("\",\"ip\":\"%s\",\"v4\":%s,\"v6\":%s,\"udp\":%s,\"nat\":\"%s\",\"map\":\"%s\",\"pin\":%s,\"router\":{\"want\":%s,\"door\":\"%s\"},\"port\":%d,\"open\":%s,\"lan\":%s,\"meet\":%s,\"carry\":%s,\"carry_max\":%d,\"carrying\":%d,\"tell\":{\"online\":%s,\"joined\":%s},\"allow\":[",
        ip4s(my_ip), have4 ? "true" : "false", have6 ? "true" : "false", udp_dead ? "false" : "true",
        !ready ? "" : have4 && ep_public(&local4) ? "none" : hard ? "hard" : "easy", map_how, pin_ok ? "true" : "false",
        door_on ? "true" : "false", !door_on ? "off" : *map_how ? ep_public(&mapped) ? "open" : "inside" : have4 && ep_public(&local4) ? "public" : map_no, port,
        fw_open ? "true" : "false", lan_on ? "true" : "false", meet_on ? "true" : "false", carry_on ? "true" : "false", carry_max, carrying, tell_online ? "true" : "false", tell_joined ? "true" : "false");
    for (int i = 0; i < nrules; i++)
        ADD("%s\"%s/%d%s%.0d\"", i ? "," : "", rules[i].proto == R_BOTH ? "both" : rules[i].proto == R_TCP ? "tcp" : "udp", rules[i].lo, rules[i].hi > rules[i].lo ? "-" : "",
            rules[i].hi > rules[i].lo ? rules[i].hi : 0);
    ADD("],\"nets\":[");
    int first = 1;
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used) {
        struct net *t = &nets[i];
        *code = 0;
        if (ready && have_card && t->state == N_JOIN) reply_code(t, code);
        ADD("%s{\"id\":\"", first ? "" : ",");
        first = 0;
        for (int k = 0; k < 4; k++) ADD("%02x", t->id[k]);
        ADD("\",\"name\":\"");
        jstr(b, cap, &n, t->name);
        ADD("\",\"mine\":%s,\"mute\":%s,\"state\":\"%s\",\"code\":\"%s\"", t->mine ? "true" : "false", t->mute ? "true" : "false",
            t->state == N_JOIN ? "joining" : t->state == N_OUT ? "out" : t->state == N_PAUSED ? "paused" : "member", code);
        if (t->state == N_PAUSED) ADD(",\"others\":%d", t->n - 1);
        ADD(",\"heard\":%s,\"asked\":%lld,\"members\":[", t->heard ? "true" : "false", t->state == N_JOIN ? (long long)(now - t->since) / 1000 : 0LL);
        for (int k = 0, f = 1; k < (t->state == N_JOIN ? 1 : t->n); k++) {
            struct peer *p = by_pub(t->state == N_JOIN ? t->owner : t->m[k]);
            if (p) ADD("%s\"%02x%02x%02x%02x\"", f ? "" : ",", p->id[0], p->id[1], p->id[2], p->id[3]), f = 0;
        }
        ADD("],\"asks\":[");
        for (int k = 0, f = 1; k < MAX_ASK && t->state != N_PAUSED; k++) if (t->ask[k].used && !t->ask[k].refused) {
            uint8_t h[32];
            crypto_blake2b(h, 32, t->ask[k].card.pub, 32);
            ADD("%s{\"id\":\"%02x%02x%02x%02x\",\"name\":\"", f ? "" : ",", h[0], h[1], h[2], h[3]), f = 0;
            jstr(b, cap, &n, t->ask[k].card.name);
            const struct photo *a = ask_photo(&t->ask[k]);
            ADD("\",\"photo\":\"%s\"}", a ? a->hex : "");
        }
        ADD("]");
        if (t->state == N_MEMBER) {
            char g[2400];
            group_status(t, g, sizeof g);
            ADD("%s", g);
        }
        ADD("}");
    }
    ADD("],\"peers\":[");
    first = 1;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        struct peer *p = &peers[i];
        int up = online(p);
        ADD("%s{\"id\":\"%02x%02x%02x%02x\",\"name\":\"", first ? "" : ",", p->id[0], p->id[1], p->id[2], p->id[3]);
        first = 0;
        jstr(b, cap, &n, p->card.name);
        ADD("\",\"photo\":\"%s", p->photo ? p->photo->hex : "");
        ADD("\",\"ip\":\"%s\",\"up\":%s,\"hint\":\"%s\",\"via\":\"%s\",\"ms\":%d,\"rx\":%llu,\"tx\":%llu,\"for\":%lld",
            ip4s(p->ip), up ? "true" : "false", hint(p),
            !up ? "" : p->bridge ? "bridge" : p->over_tcp ? "TCP" : p->cur.v6 ? "IPv6" : !ep_public(&p->cur) ? p->gate ? "router" : "LAN" : "IPv4",
            up ? p->ms : -1, (unsigned long long)p->rx, (unsigned long long)p->tx, up ? (long long)(now - p->up_at) / 1000 : 0LL);
        /* The public address of a friend stays here: windows end up in
         * pictures. One of the local network says nothing to others. */
        ADD(",\"addr\":\"%s\",\"bridge\":\"", up && !p->over_tcp && !p->bridge && !ep_public(&p->cur) ? eps(&p->cur) : "");
        if (up && p->bridge) jstr(b, cap, &n, peers[p->bridge - 1].card.name);
        ADD("\"");
        /* for the properties of the friend */
        struct path_info path = path_info(p);
        if (*path.method) {
            ADD(",\"method\":\"%s\"", path.method);
            if (path.local) ADD(",\"localPort\":%u", path.local);
            if (path.remote) ADD(",\"remotePort\":%u", path.remote);
            if (path.observed) ADD(",\"observedPort\":%u", path.observed);
            if (*path.mapping) ADD(",\"mapping\":\"%s\"", path.mapping);
        }
        if (p->tried && (!up || p->bridge)) { /* why there is no direct way */
            ADD(",\"tried\":[");
            for (size_t k = 0, f = 1; k < sizeof ways / sizeof *ways; k++) if (p->tried >> ways[k].kind & 1) ADD("%s\"%s\"", f ? "" : ",", ways[k].name), f = 0;
            ADD("]");
            if (p->tried >> K_ANSWER & 1) ADD(",\"answered\":true");
        }
        int net6 = 0;
        for (int k = 0; k < p->card.n; k++) if (p->card.c[k].kind == K_V6) net6 = 1;
        ADD(",\"ip6\":\"%s\",\"ver\":\"%s\",\"net6\":%s,\"nat\":\"%s\",\"shake\":%lld", p->in6 ? ip6s(p->id) : "", p->ver, net6 ? "true" : "false",
            !p->card.n ? "" : p->card.flags & F_NOUDP ? "noudp" : p->card.flags & F_HARD ? "hard" : "easy", up && p->w_hs ? (long long)(wall() / 1000 - p->w_hs) : -1LL);
        ADD(",\"carry\":%s,\"meets\":%s", !*p->ver || !p->knows ? "null" : p->carry ? "true" : "false", p->helps ? "true" : "false"); /* null: too old for that */
        ADD(",\"voice\":%s,\"screen\":%s", p->admitted && p->voice ? "true" : "false", p->chat && p->screen ? "true" : "false");
        ADD(",\"chat\":%s,\"unread\":%d", p->chat ? "true" : "false", chat_unread(p->id));
        ADD(",\"remote\":%s,\"lets\":%s,\"admin\":%s,\"trust\":%d,\"trust_admin\":%s", p->chat && p->remote ? "true" : "false", p->lets ? "true" : "false", p->remote && p->admin ? "true" : "false",
            trust_of(p->card.pub), trust_admin(p->card.pub) ? "true" : "false");
        ADD(",\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"key\":\"", p->mac[0], p->mac[1], p->mac[2], p->mac[3], p->mac[4], p->mac[5]);
        for (int k = 0; k < 32; k++) ADD("%02x", p->card.pub[k]);
        ADD("\"}");
    }
    ADD("]}\n");
    return b;
}
#ifdef _WIN32 /* named pipes, in win/service.c */
#define fd_close(c) pipe_close(c)
#define fd_send(c, b, n) pipe_send(c, b, n)
#define fd_recv(c, b, n) pipe_read(c, b, n)
#else
#define fd_close(c) close(c)
#define fd_send(c, b, n) send(c, b, n, MSG_NOSIGNAL | MSG_DONTWAIT)
#define fd_recv(c, b, n) recv(c, b, n, MSG_DONTWAIT)
#endif
static void client_close(struct client *c)
{
    if (c->fd < 0) return;
    int at = (int)(c - clients);
    fd_close(c->fd), c->fd = -1;
    free(c->in), c->in = 0;
    idle_since = now;
    if (voice.owner == c) voice_end("ended", 'H');
    group_client_gone(c);
    plug_client_gone(c);
    chat_client_gone(at);
}
static void client_send(struct client *c, const char *s)
{
    size_t n = strlen(s);
    if (fd_send(c->fd, s, n) != (ssize_t)n) client_close(c);
}
static void clients_event(const char *line)
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].tray) client_send(&clients[i], line);
}
static void tray_line(struct client *c)
{
    char l[64];
    int up = anyone(1), all = up + anyone(0);
    /* 1 in a call, 2 this screen is being shown, 4 a friend is using this PC, 8 this version is over */
    int busy = ((voice.peer && voice.state == VOICE_LIVE) || group_doing(G_CALL)) | (chat_showing() || group_doing(G_SHARE)) << 1 | chat_controlled() << 2 | !!*must << 3;
    unsigned v = 1 | (unsigned)is_on << 1 | (unsigned)up << 2 | (unsigned)all << 12 | (unsigned)busy << 22;
    if (v == c->told) return; /* nothing that the icon shows */
    c->told = v;
    snprintf(l, sizeof l, "state %d %d %d %d\n", is_on, up, all, busy);
    client_send(c, l);
}
/* ---- the newest version ----
 * Everybody has the same Elo, or there is no connection: so a version is over
 * when the next one comes out, and its network stays closed until the update.
 * The window gets the list of the newest one from the sites, and here it only
 * counts with the signature of the releases. A site that does not answer closes
 * nothing, and neither does the word of a friend: that one only makes Elo look
 * sooner. If the sites say later that this is the newest one, it goes on. */
static const char *release(const char *text)
{
    uint8_t b[1900], sig[64], k[32], v[3];
    char name[16] = "";
    const char *h = ELO_UPDATE_KEY;
    int n = unhex(&text, b, sizeof b - 1), friends = 0;
    if (n < 1 || unhex(&text, sig, 64) != 64 || strlen(h) != 64 || unhex(&h, k, 32) != 32 || crypto_ed25519_check(sig, k, b, (size_t)n)) return "signature";
    b[n] = 0;
    const char *at = strstr((const char *)b, "  elo-vpn-");
    if (!at || sscanf(at + 10, "%15[0-9.]", name) != 1) return "signature";
    for (n = (int)strlen(name); n && name[n - 1] == '.';) name[--n] = 0; /* of "0.28.0.tar.gz" */
    if (ver_read(name, v)) return "signature";
    look_at = now + LOOKS;
    if (memcmp(v, my_ver, 3) <= 0) {
        /* the sites show a new version only some minutes after it came out */
        for (int i = 0; i < MAX_PEERS; i++) friends |= peers[i].used && peers[i].apart == A_NEW && now - peers[i].apart_at < APART;
        if (!friends) looks = 0;
        else if (looks < 6) look_at = now + (120000LL << looks++);
        if (!*must) return 0;
        *must = 0, save_state();
        return want_on && !is_on && net_start() < 0 ? "network" : 0;
    }
    looks = 0;
    if (!strcmp(must, name)) return 0;
    if (!*must) must_at = now + (is_on && anyone(1) ? CLOSES : 0); /* nobody falls out in the middle of a game */
    strcpy(must, name), save_state();
    say("version %s is out, and this one is over", must);
    return 0;
}
static int64_t look_tick(void)
{
    struct client *c = 0;
    if (now < look_at) return look_at;
    if (is_on && (!ready || (!have4 && !have6)) && now - look_at < 600000) return now + 5000; /* the PC has just started, and has no Internet yet */
    /* an open window, or the icon, which starts one that nobody sees */
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && (clients[i].watch || (clients[i].tray && !c))) c = &clients[i];
    if (!c) return now + 3600000;
    look_at = now + 3600000; /* until it says something */
    client_send(c, "look\n");
    return look_at;
}
/* A ping goes to the Elo of the friend, through the tunnel, the way the games
 * go. Every version answers it, and no firewall of the friend stops it. */
static int on_echo(const uint8_t token[8])
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0)
        for (int k = 0; k < 4; k++) {
            struct echo *e = &clients[i].echo[k];
            if (!e->at || memcmp(&e->token, token, 8)) continue;
            char l[64];
            snprintf(l, sizeof l, "pong %ld %lld\n", e->seq, (long long)(micro() - e->at));
            e->at = 0;
            client_send(&clients[i], l);
            return 1;
        }
    return 0;
}
static struct peer *peer_find(const char *who) /* id, address or name */
{
    char id[9];
    struct peer *f = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
        struct peer *p = &peers[i];
        snprintf(id, sizeof id, "%02x%02x%02x%02x", p->id[0], p->id[1], p->id[2], p->id[3]);
        if (!strcmp(who, id) || !strcmp(who, ip4s(p->ip)) || !strcasecmp(who, ip6s(p->id))) return p;
        if (!f && !strcasecmp(who, p->card.name)) f = p;
    }
    return f;
}
static const char *echo_send(struct client *c, char *arg) /* "SEQ WHO" */
{
    char *who;
    long seq = strtol(arg, &who, 10);
    struct peer *p = *who == ' ' ? peer_find(who + 1) : 0;
    if (!p) return "unknown";
    if (p->state != S_UP) return "not_up";
    struct echo *e = &c->echo[c->necho++ & 3];
    uint8_t b[9] = {'E'};
    rnd(&e->token, 8), memcpy(b + 1, &e->token, 8);
    e->seq = seq, e->at = micro();
    ctl_send(p, b, 9);
    return 0;
}
/* what chat.c needs from here */
int64_t chat_mono(void) { return mono(); }
int64_t chat_clock(void) { return wall(); }
void chat_random(void *p, size_t n) { rnd(p, n); }
void chat_changed(void) { dirty = 1; }
void chat_notice(const char *line) { clients_event(line); }
void chat_tell(int client, const char *line)
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && clients[i].watch && (client < 0 || client == i)) client_send(&clients[i], line);
}
int chat_send(const uint8_t id[4], const void *b, size_t n)
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && !memcmp(peers[i].id, id, 4)) {
        if (peers[i].state != S_UP) return -1;
        if (n) ctl_send(&peers[i], b, n);
        return 0;
    }
    return -1;
}
int chat_trust(const uint8_t id[4])
{
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].admitted && !memcmp(peers[i].id, id, 4)) return trust_of(peers[i].card.pub);
    return 0;
}
int chat_keeps(const uint8_t id[4])
{
    if (!MY_ADMIN) return -1;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].admitted && !memcmp(peers[i].id, id, 4)) return trust_admin(peers[i].card.pub);
    return 0;
}
int chat_people(void)
{
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0 && (clients[i].watch || clients[i].tray)) return 1;
    return 0;
}
static struct net *net_by_id(const char *h);
static int id_is(const uint8_t k[32], const char *h);
#include "group.h"
#include "plug.h"
/* "WHO TEXT", for say, offer, share, control, take, drop, filed and path */
static const char *chat_order(struct client *c, const char *what, char *arg)
{
    char *rest = strchr(arg, ' ');
    if (rest) *rest++ = 0;
    struct peer *p = peer_find(arg);
    if (!p) return "unknown";
    int share = !strcmp(what, "share"), control = !strcmp(what, "control");
    int asks = share || control || !strcmp(what, "say") || !strcmp(what, "offer"), take = !strcmp(what, "take");
    if ((asks || take) && p->state != S_UP) return "not_up";
    if (asks && !p->chat) return "no_chat"; /* the one of "take" wrote first, maybe before it said what it can do */
    if (share && !p->screen) return "no_screen";
    if (control && !p->remote) return "no_remote";
    return chat_command((int)(c - clients), what, p->id, p->card.name, rest ? rest : arg + strlen(arg));
}
#ifdef _WIN32
/* A friend who uses this PC also as administrator, see win/admin.c.
 *   on ID [KEY]      always, or only during the use with this key. It counts
 *                    only from a program that runs as administrator itself:
 *                    then Windows asked the person, and no other program can
 *   off ID [KEY]     not any more, and anybody here may say that
 *   hands ID KEY     the window that lets that friend in wants the helper */
static uint8_t admin_key[8]; /* of the use that has it */
static const char *as_admin(struct client *c, char *arg, char *out, size_t cap)
{
    char *who = strchr(arg, ' '), *use = who ? strchr(who + 1, ' ') : 0;
    uint8_t k[8];
    if (who) *who++ = 0;
    if (use) *use++ = 0;
    const int on = !strcmp(arg, "on");
    const char *h = use;
    struct peer *p = who ? peer_find(who) : 0;
    if (!p || !p->admitted || !id_is(p->card.pub, who)) return "unknown";
    if (use && (strlen(use) != 16 || unhex(&h, k, 8) != 8)) return "command";
    if (!strcmp(arg, "hands")) {
        if (!use || !chat_admin_now((int)(c - clients), p->id, k)) return "denied";
        if (admin_runs() && memcmp(k, admin_key, 8)) return "busy"; /* somebody else is signed in here too, and has a friend at it */
        strcpy(out, "got ");
        if (admin_start(pipe_program(c->fd), out + 4, cap - 5)) return "helper";
        memcpy(admin_key, k, 8), strcat(out, "\n");
        return 0;
    }
    if (on ? !pipe_admin(c->fd) : !!strcmp(arg, "off")) return on ? "denied" : "command";
    if (use) return chat_admin(p->id, k, on);
    for (int i = 0; i < ntrust; i++) if (!memcmp(trusts[i].pub, p->card.pub, 32)) return trusts[i].admin = on, save_state(), NULL;
    return on ? "unknown" : 0; /* that friend has to be let in without a question first */
}
void chat_admin_over(const uint8_t use[8]) { if (!memcmp(use, admin_key, 8)) admin_stop(); }
#else
static const char *as_admin(struct client *c, char *arg, char *out, size_t cap) { return (void)c, (void)arg, (void)out, (void)cap, "command"; }
void chat_admin_over(const uint8_t use[8]) { (void)use; }
#endif
/* the person clicked the notice of a message: the chat of that friend comes up */
static void show_chat(void)
{
    char l[24];
    snprintf(l, sizeof l, "open %s\n", show_id);
    if (*show_id && now - show_at < 30000 && watched()) chat_tell(-1, l), *show_id = 0;
}
static void push(void)
{
    char *s = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0 && clients[i].watch) client_send(&clients[i], s ? s : (s = status()));
        if (clients[i].fd >= 0 && clients[i].tray && dirty) tray_line(&clients[i]);
    }
    dirty = 0;
}
#ifndef _WIN32
/* the person at the screen, and root */
static int allowed(int fd)
{
    struct ucred u;
    socklen_t n = sizeof u;
    char p[64], l[128];
    int ok = 0;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &u, &n)) return 0;
    if (no_auth || u.uid == 0 || u.uid == getuid()) return 1;
    snprintf(p, sizeof p, "/run/systemd/users/%u", u.uid);
    FILE *f = fopen(p, "re");
    while (f && fgets(l, sizeof l, f)) if (!strcmp(l, "STATE=active\n") || !strcmp(l, "STATE=online\n")) ok = 1;
    if (f) fclose(f);
    return ok;
}
#endif
/* "both/25565,7777-7780": everything in the text is valid, or nothing is.
 * Without a protocol it is both. Returns how many rules, or -1. */
static int parse_rules(const char *s, struct rule r[MAX_RULES])
{
    uint8_t proto = R_BOTH;
    int n = 0;
    if (!strncmp(s, "tcp/", 4)) proto = R_TCP, s += 4;
    else if (!strncmp(s, "udp/", 4)) proto = R_UDP, s += 4;
    else if (!strncmp(s, "both/", 5)) s += 5;
    for (;; s++) {
        long v[2] = {0, 0};
        int k = 0;
        for (;; s++) {
            char *e;
            if (!isdigit((unsigned char)*s)) return -1;
            v[k++] = strtol(s, &e, 10), s = e;
            if (*s != '-' || k == 2) break;
        }
        if (k == 1) v[1] = v[0];
        if (v[0] < 1 || v[1] < v[0] || v[1] > 65535 || n == MAX_RULES) return -1;
        r[n++] = (struct rule){proto, (uint16_t)v[0], (uint16_t)v[1]};
        if (!*s) return n;
        if (*s != ',') return -1;
    }
}
static int id_is(const uint8_t k[32], const char *h)
{
    uint8_t b[32];
    char t[9];
    crypto_blake2b(b, 32, k, 32);
    snprintf(t, sizeof t, "%02x%02x%02x%02x", b[0], b[1], b[2], b[3]);
    return !strcmp(t, h);
}
static struct net *net_by_id(const char *h)
{
    char t[9];
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used) {
        snprintf(t, sizeof t, "%02x%02x%02x%02x", nets[i].id[0], nets[i].id[1], nets[i].id[2], nets[i].id[3]);
        if (!strncmp(h, t, 8) && (!h[8] || h[8] == ' ')) return &nets[i];
    }
    return 0;
}
static void command(struct client *c, char *l)
{
    char *arg = strchr(l, ' '), out[80];
    const char *err = 0;
    if (arg) *arg++ = 0;
    else arg = l + strlen(l);
    if (!strcmp(l, "status")) {
        client_send(c, status());
        return;
    }
    if (!strcmp(l, "watch") || !strcmp(l, "tray")) {
        if (*l == 'w') {
            c->watch = 1, client_send(c, status()), next_push = now, chat_all((int)(c - clients)), group_all((int)(c - clients)), show_chat();
            if (c->fd >= 0 && voice.peer && voice.state == VOICE_IN) voice_event(c, "incoming");
        }
        else c->tray = 1, tray_line(c);
        return;
    }
    if (!strcmp(l, "audio")) return voice_frame(c, arg);
    if (!strcmp(l, "gaudio")) return group_frame(c, arg);
    if (!strcmp(l, "voice")) {
        err = voice_command(c, arg);
        if (err) snprintf(out, sizeof out, "err %s\n", err);
        if (c->fd >= 0) client_send(c, err ? out : "ok\n");
        return;
    }
    if (!strcmp(l, "photo")) {
        if (!strncmp(arg, "get ", 4) && strlen(arg + 4) == 32) {
            struct photo *a = mine_photo;
            if (a && strcmp(a->hex, arg + 4)) a = 0;
            for (int i = 0; !a && i < MAX_PEERS; i++)
                if (peers[i].photo && !strcmp(peers[i].photo->hex, arg + 4)) a = peers[i].photo;
            for (int i = 0; !a && i < MAX_NETS; i++) for (int k = 0; !a && nets[i].used && k < MAX_ASK; k++) {
                struct ask *q = &nets[i].ask[k];
                if (q->used && q->photo && !q->missing && !strcmp(q->photo->hex, arg + 4)) a = q->photo;
            }
            client_send(c, a ? photo_line(a) : "err unknown\n");
            return;
        }
        struct photo *old = mine_photo, *a = 0;
        if (strcmp(arg, "clear") && (strncmp(arg, "set ", 4) || !(a = photo_read(arg + 4)))) err = "photo";
        if (!err) {
            mine_photo = a;
            if (save_state()) mine_photo = old, free(a), err = "save";
            else {
                free(old);
                for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
                    struct peer *p = &peers[i];
                    p->sending = 0;
                    if (p->state == S_UP && p->admitted && p->photos) about(p, 0), ask_soon(p);
                }
            }
        }
    } else if (!strcmp(l, "create")) {
        err = net_create(arg);
    } else if (!strcmp(l, "paste")) {
        err = paste(arg);
    } else if (!strcmp(l, "finish")) {
        struct net *t = net_by_id(arg);
        char *text = strchr(arg, ' ');
        uint8_t b[BLOB_MAX];
        int n;
        err = t && text ? code_open(b, text + 1, &n) : "code";
        if (!err) err = b[0] == C_CONFIRM ? confirm_join(b, n, t) : "code";
    } else if (!strcmp(l, "pause")) { /* NET 1, or NET 0 to go on */
        struct net *t = net_by_id(arg);
        char *on = strchr(arg, ' ');
        int to = on && on[1] == '1' ? N_PAUSED : N_MEMBER;
        if (!t || !on) err = "unknown";
        else if (t->state != N_MEMBER && t->state != N_PAUSED) err = "not_member";
        else if (t->state != to) {
            if (to == N_PAUSED) group_leave_net(t);
            else quiet_until = now + ONLINE_QUIET; /* everybody that is there arrives at once */
            t->state = to, peers_sync(), save_state();
        }
    } else if (!strcmp(l, "mute")) { /* NET 1, or NET 0 to hear of it again */
        struct net *t = net_by_id(arg);
        char *on = strchr(arg, ' ');
        if (!t || !on || (on[1] != '0' && on[1] != '1')) err = "unknown";
        else t->mute = on[1] == '1', save_state();
    } else if (!strcmp(l, "leave") || !strcmp(l, "confirm") || !strcmp(l, "invite") || !strcmp(l, "reinvite") || !strcmp(l, "rename") || !strcmp(l, "kick") ||
               !strcmp(l, "admit") || !strcmp(l, "refuse")) {
        struct net *t = net_by_id(arg);
        char *rest = strchr(arg, ' ');
        rest = rest ? rest + 1 : arg + strlen(arg);
        if (!t) err = "unknown";
        else if (*l == 'l') net_leave(t);
        else if (!t->mine) err = "not_owner";
        else if (t->state == N_PAUSED && (!strcmp(l, "invite") || !strcmp(l, "admit"))) err = "paused";
        else if (!strcmp(l, "invite") || !strcmp(l, "confirm")) {
            char code[CODE_MAX + 1];
            if (*l == 'i') { /* it may be for a friend that got lost, and its Elo begins to search when it is pasted */
                err = invite_code(t, rest, code);
                for (int i = 0; !err && i < MAX_PEERS; i++) if (peers[i].used) peers[i].hope = now + FRESH;
            }
            else {
                struct peer *guest = 0;
                for (int i = 1; i < t->n; i++) if (id_is(t->m[i], rest)) guest = by_pub(t->m[i]);
                err = confirm_code(c, t, guest, code);
                if (c->confirming) return;
            }
            if (!err) { /* return the code */
                client_send(c, strcat(code, "\n"));
                return;
            }
        } else if (!strcmp(l, "reinvite")) {
            for (int i = 0; i < MAX_ASK; i++) ask_clear(&t->ask[i]);
            rnd(t->secret, 16), save_state();
        }
        else if (!strcmp(l, "rename")) {
            char nm[200];
            snprintf(nm, sizeof nm, "%s", rest), name_clean(nm);
            if (!*nm) err = "name";
            else strcpy(t->name, nm), roster_sign(t), tell_roster(t, 0), save_state();
        } else {
            err = "unknown";
            for (int i = 1; *l == 'k' && i < t->n; i++) if (id_is(t->m[i], rest)) {
                expel(t, i), err = 0;
                break;
            }
            for (int i = 0; *l != 'k' && i < MAX_ASK; i++) if (t->ask[i].used && id_is(t->ask[i].card.pub, rest)) {
                struct ask k = t->ask[i];
                if (*l == 'a') err = admit(t, &k.card, k.from.port ? &k.from : 0);
                else t->ask[i].refused = 1, err = 0;
                break;
            }
        }
    } else if (!strcmp(l, "on") || !strcmp(l, "off")) {
        int on = l[1] == 'n';
        if (want_on != on) want_on = on, save_state();
        if (on && !is_on && net_start() < 0) err = *must ? "update" : "network";
        if (!on && is_on) net_down();
        *(!on ? run_error : out) = 0;
    } else if (!strcmp(l, "name")) {
        char nm[200];
        snprintf(nm, sizeof nm, "%s", arg);
        name_clean(nm);
        if (!*nm) err = "name";
        else strcpy(my_name, nm), save_state(), card_dirty = ready;
    } else if (!strcmp(l, "open") || !strcmp(l, "lan")) {
        int v = *arg == '1';
        *(*l == 'o' ? &fw_open : &lan_on) = v;
        save_state();
        if (is_on && firewall()) err = "firewall";
    } else if (!strcmp(l, "router")) { /* whether to ask it for an open port */
        int on = *arg == '1';
        if (on != door_on) {
            door_on = on, save_state();
            if (is_on && on) helper_stop(), helper_closing = 0, helper_start();
            else if (is_on) {
                door_shut(), card_dirty = 1;
                if (!resolved) helper_start(); /* it was still looking up the names */
            }
        }
    } else if (!strcmp(l, "relay_max")) { /* Mbit/s, 0 for no limit */
        char *end;
        long v = strtol(arg, &end, 10);
        if (end == arg || *end || v < 0 || v > 100000) err = "command";
        else carry_max = (int)v, save_state();
    } else if (!strcmp(l, "meet") || !strcmp(l, "relay")) {
        *(*l == 'm' ? &meet_on : &carry_on) = *arg == '1', save_state();
        for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state == S_UP) about(&peers[i], 0), ask_soon(&peers[i]);
    } else if (!strcmp(l, "trust")) { /* ID 0..7: what this friend may use without a question, 0 to be asked */
        char *can = strchr(arg, ' ');
        if (can) *can++ = 0;
        struct peer *p = peer_find(arg);
        if (!p || !p->admitted || !id_is(p->card.pub, arg)) err = "unknown"; /* only the id: the name is what that friend says it is */
        else if (!can || *can < '0' || *can > '7' || can[1]) err = "command";
        else if (trust_set(p->card.pub, *can - '0')) err = "full";
        else {
            save_state();
            if (p->state == S_UP) about(p, 0), ask_soon(p);
        }
    } else if (!strcmp(l, "admin")) {
        *out = 0, err = as_admin(c, arg, out, sizeof out);
        if (!err && *out) {
            client_send(c, out);
            return;
        }
    } else if (!strcmp(l, "let_go")) { /* whoever is using this PC stops now */
        chat_let_go();
    } else if (!strcmp(l, "out")) { /* ID: with the key for it, Ctrl and F3. That friend also has to ask the next time */
        struct peer *p = peer_find(arg);
        if (!p || !id_is(p->card.pub, arg)) err = "unknown";
        else {
            char t[80];
            const int free = trust_of(p->card.pub);
            chat_let_go();
            if (free) trust_set(p->card.pub, 0), save_state();
            if (free && p->state == S_UP) about(p, 0), ask_soon(p);
            snprintf(t, sizeof t, "out %s\t%s\t%d\n", arg, p->card.name, !!free), chat_notice(t);
        }
    } else if (!strcmp(l, "tell")) { /* online 0|1, joined 0|1: the notices */
        int *v = !strncmp(arg, "online ", 7) ? &tell_online : !strncmp(arg, "joined ", 7) ? &tell_joined : 0;
        if (!v || (arg[7] != '0' && arg[7] != '1')) err = "command";
        else *v = arg[7] == '1', save_state();
    } else if (!strcmp(l, "allow") || !strcmp(l, "deny")) {
        struct rule r[MAX_RULES], old[MAX_RULES];
        int k = parse_rules(arg, r), n = nrules;
        memcpy(old, rules, sizeof old);
        if (k < 0) err = "port";
        for (int i = 0; i < k && !err; i++) {
            if (*l == 'd') rule_del(r[i]);
            else if (rule_add(r[i])) err = "full", memcpy(rules, old, sizeof old), nrules = n;
        }
        if (!err && is_on && firewall()) { /* back to what worked: a refused rule must not stay */
            err = "firewall", memcpy(rules, old, sizeof old), nrules = n;
            firewall();
        }
        if (!err) save_state();
    } else if (!strcmp(l, "say") || !strcmp(l, "offer") || !strcmp(l, "share") || !strcmp(l, "control") || !strcmp(l, "take") || !strcmp(l, "drop") || !strcmp(l, "filed") || !strcmp(l, "path")) {
        err = chat_order(c, l, arg);
        if (!err) {
            client_send(c, "ok\n");
            return;
        }
    } else if (!strcmp(l, "reading")) {
        struct peer *p = *arg ? peer_find(arg) : 0;
        chat_reading((int)(c - clients), p ? p->id : 0);
        group_reading((int)(c - clients), !p && *arg ? net_by_id(arg) : 0);
    } else if (!strcmp(l, "show")) {
        snprintf(show_id, sizeof show_id, "%.8s", arg), show_at = now, show_chat();
    } else if (*l == 'g') {
        err = group_command(c, l, arg);
    } else if (!strcmp(l, "plugins")) {
        err = plug_list(c, arg);
    } else if (!strcmp(l, "plugin")) {
        err = plug_door(c, arg);
    } else if (!strcmp(l, "ping")) {
        err = echo_send(c, arg);
        if (!err) { /* nothing changed: no news for the others */
            client_send(c, "ok\n");
            return;
        }
    } else if (!strcmp(l, "retry")) {
        for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) anew(&peers[i]);
        for (int i = 0; i < MAX_NETS; i++) if (nets[i].used) nets[i].since = now, nets[i].next_ask = 0;
        if (is_on && !anyone(1)) refresh();
        else if (is_on) {
            if (ready) confirm_stun();
            for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state != S_UP) search(&peers[i], 120000);
        }
    } else if (!strcmp(l, "release")) {
        err = release(arg);
    } else if (!strcmp(l, "quit")) quitting = 1;
    else err = "command";
    dirty = 1;
    if (err) snprintf(out, sizeof out, "err %s\n", err);
    client_send(c, err ? out : "ok\n");
}
/* Only local photos and signed membership lists need long lines. */
static int line_too_long(const char *line, size_t len)
{
    if (len < 4095 || !strncmp(line, "photo set ", 10)) return 0;
    return len > CODE_MAX + 256 || (strncmp(line, "paste ", 6) && strncmp(line, "finish ", 7));
}
#define CLIENT_BUF (2 * PHOTO_BYTES + 16)
static void client_lines(struct client *c)
{
    char *e;
    while (!c->confirming && (e = strchr(c->in, '\n'))) {
        size_t k = (size_t)(e - c->in);
        if (line_too_long(c->in, k)) return client_close(c);
        static char line[CLIENT_BUF];
        memcpy(line, c->in, k), line[k] = 0;
        c->len -= (int)k + 1;
        memmove(c->in, e + 1, (size_t)c->len + 1);
        command(c, line);
        if (c->fd < 0) return;
    }
    if (c->len >= CLIENT_BUF - 1 || (!c->confirming && line_too_long(c->in, (size_t)c->len))) client_close(c);
}
static void on_client(struct client *c)
{
    ssize_t n = fd_recv(c->fd, c->in + c->len, (size_t)(CLIENT_BUF - 1 - c->len));
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) return client_close(c);
    c->len += (int)n, c->in[c->len] = 0;
    client_lines(c);
}
static void confirm_tick(void)
{
    if (ready && now < confirm_until && confirm_wait != confirm_got) return;
    confirm_until = 0;
    if (ready && confirm_got) {
        /* Do not infer a hard NAT from one new port and one stale one. */
        for (int i = 0; i < nstun; i++) if ((confirm_wait & ~confirm_got) & (1u << i)) stuns[i].ok = 0;
        card_dirty = 1;
    }
    if (ready && card_dirty) card_dirty = 0, make_card();
    for (int i = 0; i < MAX_CLIENTS; i++) {
        struct client *c = &clients[i];
        if (c->fd < 0 || !c->confirming) continue;
        c->confirming = 0;
        char code[CODE_MAX + 1];
        const char *err = confirm_code(0, net_by_key(c->net), by_pub(c->guest), code);
        if (err) snprintf(code, sizeof code, "err %s", err);
        client_send(c, strcat(code, "\n"));
        if (c->fd >= 0) client_lines(c); /* keep replies in request order */
    }
}
#ifdef _WIN32
static void on_connect(void)
{
    int c; /* the pipe itself only lets in who is allowed */
    while ((c = pipe_accept()) >= 0) {
        clients[c] = (struct client){.fd = c, .in = malloc(CLIENT_BUF)};
        if (!clients[c].in) clients[c].fd = -1, pipe_close(c);
    }
}
#else
static void on_connect(void)
{
    int fd = accept4(lsock, 0, 0, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return;
    for (int i = 0; i < MAX_CLIENTS && allowed(fd); i++) if (clients[i].fd < 0) {
        clients[i] = (struct client){.fd = fd, .in = malloc(CLIENT_BUF)};
        if (!clients[i].in) break;
        int big = 4 << 20; /* the news of a large network go out at once */
        if (setsockopt(fd, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
        watch_fd(fd, T_CLIENT, (unsigned)i, 0);
        return;
    }
    if (send(fd, "err denied\n", 11, MSG_NOSIGNAL) < 0) {}
    close(fd);
}
#endif

/* ---------------------------------------------------------------- main */
static int64_t tick(void)
{
    int64_t next = now + 3600000;
    int has_client = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) if (clients[i].fd >= 0) has_client = 1;
    if (confirm_until) confirm_tick();
    if (confirm_until) SOON(confirm_until);
    if (*must && is_on && now >= must_at) say("the network closes: update Elo"), net_down();
    if (*must && is_on) SOON(must_at);
    int64_t look_next = look_tick();
    SOON(look_next);
#ifndef USER_NET
    if (is_on && fw_old && firewall()) say("the firewall rules were refused");
#endif
    if (is_on) {
        if (net_check && now >= net_check) {
            net_check = 0;
            if (local_addrs()) refresh();
            else home_look(); /* the router can be another one */
        }
        if (net_check) SOON(net_check);
        if (now >= next_helper) helper_start();
        SOON(next_helper);
        stun_tick();
        SOON(next_stun);
        if (card_dirty && ready && !confirm_until) card_dirty = 0, make_card();
        int trying = 0, up = 0, searching = 0, bridged = 0;
        away = 0;
        for (int i = 0; i < MAX_PEERS; i++) away += peers[i].used && wants_path(&peers[i]);
        for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used) {
            int64_t t = peer_tick(&peers[i]);
            if (peers[i].state == S_TRY) trying = 1;
            else if (peers[i].state == S_UP) up = 1, bridged |= !!peers[i].bridge;
            else searching = 1;
            SOON(t);
        }
        for (int i = 0; ready && have_card && i < MAX_NETS; i++) if (nets[i].used && nets[i].state == N_JOIN) SOON(join_tick(&nets[i]));
        for (int i = 0; ready && have_card && i < MAX_NETS; i++) if (nets[i].used && nets[i].mine) SOON(ask_tick(&nets[i]));
        if (!searching && !bridged && tlisten >= 0) tcp_listen(0);
        for (int i = 0; i < MAX_TCP; i++)
            if (tcps[i].fd >= 0 && !tcps[i].up && now - tcps[i].born > 10000) tcp_close(i);
        if (trying || up) {
            if (now >= next_wg) {
                next_wg = now + (trying ? 250 : watched() || bridged ? 3000 : 15000);
                nl_wg_dump(if_wg, on_wg);
                for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].w_ok) wg_news(&peers[i]);
            }
            SOON(next_wg);
        }
        if (watched()) {
            if (now >= next_push) {
                next_push = now + 3000;
                for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].state == S_UP) echo(&peers[i]);
                dirty = 1;
            }
            SOON(next_push);
        }
    }
    if (save_at && now >= save_at) save_state();
    if (save_at) SOON(save_at);
    int64_t call_next = voice_tick();
    SOON(call_next);
    int64_t chat_next = chat_tick(now);
    SOON(chat_next);
    int64_t group_next = group_tick();
    SOON(group_next);
    int64_t plug_next = plug_tick();
    SOON(plug_next);
    int64_t online_next = online_tick();
    SOON(online_next);
    if (dirty) push();
    if (!stay && !has_client) { /* the app is closed: nothing keeps running */
        if (now - idle_since > 60000) quitting = 1;
        SOON(idle_since + 60001);
    }
    return next;
}
#ifdef _WIN32
static int listen_socket(void)
{
    if (pipe_open(sock_path)) exit(1);
    return 0;
}
#else
static int listen_socket(void)
{
    const char *n = getenv("LISTEN_FDS"), *p = getenv("LISTEN_PID");
    if (n && p && atoi(p) == getpid() && atoi(n) == 1) {
        fcntl(3, F_SETFD, FD_CLOEXEC);
        fcntl(3, F_SETFL, O_NONBLOCK);
        return 3;
    }
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path);
    unlink(sock_path);
    if (fd < 0 || bind(fd, (void *)&a, sizeof a) || chmod(sock_path, 0666) || listen(fd, 8)) {
        say("%s: %s", sock_path, strerror(errno));
        exit(1);
    }
    return fd;
}
#endif
/* elod verify FILE SIGNATURE: did the key of the releases sign this file? */
static int verify_main(const char *file, const char *sigfile)
{
    static uint8_t b[65536];
    uint8_t sig[65], k[32];
    const char *h = ELO_UPDATE_KEY;
    FILE *f = fopen(file, "re"), *g = fopen(sigfile, "re");
    size_t n = f ? fread(b, 1, sizeof b, f) : 0, m = g ? fread(sig, 1, sizeof sig, g) : 0;
    if (f) fclose(f);
    if (g) fclose(g);
    if (n && n < sizeof b && m == 64 && strlen(h) == 64 && unhex(&h, k, 32) == 32 && !crypto_ed25519_check(sig, k, b, n)) return 0;
    fprintf(stderr, "elo: the signature is not valid\n");
    return 1;
}
/* ---- the command line. srv_*: the way to the service, on Windows a pipe */
#ifndef _WIN32
static int srv_fd = -1;
static int srv_open(const char *name)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof a.sun_path, "%s", name);
    srv_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (!connect(srv_fd, (void *)&a, sizeof a)) return 0;
    fprintf(stderr, "elo: the service does not answer: %s\n", strerror(errno));
    return -1;
}
static int srv_send(const char *b) { return send(srv_fd, b, strlen(b), MSG_NOSIGNAL) < 0 ? -1 : 0; }
/* 0 = it closed, -1 = nothing came in ms milliseconds (ms < 0: waits for ever) */
static int srv_recv(char *b, size_t n, int ms)
{
    struct pollfd p = {.fd = srv_fd, .events = POLLIN};
    if (ms >= 0 && poll(&p, 1, ms) <= 0) return -1;
    ssize_t r = recv(srv_fd, b, n, 0);
    return r < 0 ? 0 : (int)r;
}
static void srv_show(const char *b, size_t n) { fwrite(b, 1, n, stdout), fflush(stdout); }
#endif
/* elod ping WHO: four times, one each second */
static int ping_main(const char *who)
{
    char in[1024], q[600];
    int len = 0, got = 0;
    double low = 0, high = 0, sum = 0;
    for (int seq = 1; seq <= 4; seq++) {
        int64_t start = mono(), end = start + 2000;
        int done = 0;
        snprintf(q, sizeof q, "ping %d %.500s\n", seq, who);
        if (srv_send(q)) return 1;
        while (!done) {
            char *e;
            while (!done && (e = memchr(in, '\n', (size_t)len))) {
                int at;
                long long us;
                *e = 0;
                if (!strncmp(in, "err", 3)) {
                    fprintf(stderr, "elo: %s\n", !strcmp(in, "err unknown") ? "nobody here has this name or address" : !strcmp(in, "err not_up") ? "this friend is not connected now" : in);
                    return 1;
                }
                if (sscanf(in, "pong %d %lld", &at, &us) == 2 && at == seq) {
                    double ms = (double)us / 1000;
                    printf("%d: %.2f ms\n", seq, ms);
                    low = !got || ms < low ? ms : low, high = ms > high ? ms : high, sum += ms, got++, done = 1;
                }
                len -= (int)(e + 1 - in), memmove(in, e + 1, (size_t)len);
            }
            int64_t left = end - mono();
            if (done) break;
            int n = left > 0 ? srv_recv(in + len, sizeof in - (size_t)len, (int)left) : -1;
            if (!n) return 1;
            if (n < 0) {
                printf("%d: no answer\n", seq);
                break;
            }
            len += n;
        }
        fflush(stdout);
        int64_t rest = start + 1000 - mono();
        if (seq < 4 && rest > 0) usleep((unsigned)rest * 1000);
    }
    printf("%d of 4 answered", got);
    if (got) printf(", %.2f / %.2f / %.2f ms (lowest, average, highest)", low, sum / got, high);
    puts("");
    return !got;
}
static int client_main(int argc, char **argv)
{
    static char b[70000];
    int bad = 0, first = 1, len = 0, follow = !strcmp(argv[0], "watch") || !strcmp(argv[0], "tray");
    for (int i = 0; i < argc; i++) {
        size_t n = strlen(b);
        snprintf(b + n, CODE_MAX + 256 - n, "%s%s", i ? " " : "", argv[i]);
    }
    for (char *c = b; *c; c++) if (*c == '\n') *c = ' ';
    if (srv_open(sock_path)) return 1;
    if (!strcmp(argv[0], "ping") && argc > 1) return ping_main(b + 5);
    strcat(b, "\n");
    if (srv_send(b)) return 1;
    for (;;) { /* whole lines, so that no letter is cut in two */
        int n = srv_recv(b + len, sizeof b - (size_t)len, -1);
        if (n <= 0) break;
        len += n;
        int whole = b[len - 1] == '\n';
        if (!whole && len < (int)sizeof b) continue;
        if (first && len > 3 && !strncmp(b, "err", 3)) bad = 1;
        first = 0;
        srv_show(b, (size_t)len), len = 0;
        if (whole && !follow) break; /* with hundreds of friends one line is longer than b */
    }
    return bad;
}
#ifndef _WIN32
/* The picture of a shared screen goes over TCP, and the window wants BBR for it
 * (Steady, in screen_ui.h). Any program may choose it once the kernel has it, and
 * the kernel brings it when it is asked by who has the permission of this
 * service. Where there is none nothing changes. */
static void bring_bbr(void)
{
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s >= 0) setsockopt(s, IPPROTO_TCP, TCP_CONGESTION, "bbr", 3), close(s);
}
#endif
#ifdef _WIN32
int elo_main(int argc, char **argv)
{
    snprintf(sock_path, sizeof sock_path, "\\\\.\\pipe\\elo");
    snprintf(state_path, sizeof state_path, "%sData\\state", win_dir());
#else
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "owner")) return owner_main(argc - 1, argv + 1);
    const char *dir = getenv("STATE_DIRECTORY");
    snprintf(sock_path, sizeof sock_path, "/run/elo/elo.sock");
    snprintf(state_path, sizeof state_path, "%s/state", dir ? dir : "/var/lib/elo");
#endif
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "--stay")) stay = 1;
        else if (!strcmp(argv[i], "--any-user")) no_auth = 1;
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "--version")) return puts("elo " ELO_VERSION), 0;
        else if (!strcmp(argv[i], "--sock") && i + 1 < argc) snprintf(sock_path, sizeof sock_path, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) snprintf(state_path, sizeof state_path, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--stun") && i + 1 < argc) stun_arg = argv[++i];
        else {
            fprintf(stderr, "usage: elod [--stay] [-v]           run the service\n"
                            "       elod status | on | off | name TEXT | open 0|1 | lan 0|1 | create NAME | paste CODE\n"
                            "            leave NET | pause NET 0|1 | mute NET 0|1 | rename NET NAME | invite NET CODE | confirm NET ID | finish NET CODE | reinvite NET | kick NET ID | admit NET ID | refuse NET ID\n"
                            "            allow 25565 | allow tcp/80,8000-8010 | deny udp/7777 | meet 0|1 | relay 0|1 | relay_max MBITS | router 0|1 | retry | watch | quit\n"
                            "            ping NAME, or an address or id | say WHO TEXT\n"
                            "            trust ID 0..7 (uses this PC without asking: 1 mouse + 2 keyboard + 4 controller) | let_go (ends it now) | out ID (that friend also has to ask the next time)\n"
                            "            admin on|off ID (Windows: that friend also gets to what belongs to the administrator)\n"
                            "            verify SHA256SUMS SHA256SUMS.sig\n");
            return 2;
        }
    }
    if (argc - i == 3 && !strcmp(argv[i], "verify")) return verify_main(argv[i + 1], argv[i + 2]);
    if (i < argc) return client_main(argc - i, argv + i);

    now = idle_since = mono(), look_at = now + 20000; /* a window that opens now asks by itself */
    uint8_t m[8];
    ver_read(ELO_VERSION, my_ver), crypto_blake2b_keyed(m, 8, pass, 32, (const uint8_t *)"elo code 1", 10), memcpy(code_mark, m, 2);
    for (int k = 0; k < MAX_CLIENTS; k++) clients[k].fd = -1;
    for (int k = 0; k < MAX_TCP; k++) tcps[k].fd = -1;
#ifdef _WIN32
    load_state();
    lsock = listen_socket();
    watch_network();
#else
    umask(077);
    struct rlimit fds; /* the search opens many ports */
    if (!getrlimit(RLIMIT_NOFILE, &fds) && fds.rlim_cur < fds.rlim_max) fds.rlim_cur = fds.rlim_max < 65536 ? fds.rlim_max : 65536, setrlimit(RLIMIT_NOFILE, &fds);
    ep = epoll_create1(EPOLL_CLOEXEC);
    sigset_t ss;
    sigemptyset(&ss), sigaddset(&ss, SIGTERM), sigaddset(&ss, SIGINT), sigaddset(&ss, SIGCHLD), sigaddset(&ss, SIGPIPE);
    sigprocmask(SIG_BLOCK, &ss, 0);
    sigfd = signalfd(-1, &ss, SFD_CLOEXEC | SFD_NONBLOCK);
    load_state(), bring_bbr();
    lsock = listen_socket();
    struct sockaddr_nl nl = {.nl_family = AF_NETLINK, .nl_groups = RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR | RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE};
    nlmon = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    bind(nlmon, (void *)&nl, sizeof nl);
    watch_fd(lsock, T_LISTEN, 0, 0), watch_fd(nlmon, T_NL, 0, 0), watch_fd(sigfd, T_SIG, 0, 0);
#endif
    if (want_on) net_start();

    while (!quitting) {
        struct epoll_event ev[32];
        now = mono();
        int64_t next = tick();
        if (quitting) break;
        now = mono();
        int64_t turn = late_go();
        if (turn < next) next = turn;
        int n = epoll_wait(ep, ev, 32, next <= now ? 0 : next - now > 3600000 ? 3600000 : (int)(next - now));
        now = mono();
        for (int k = 0; k < n; k++) {
            unsigned a = (unsigned)(ev[k].data.u64 >> 24 & 0xffffff), b = (unsigned)(ev[k].data.u64 & 0xffffff);
            switch (ev[k].data.u64 >> 48) {
#ifdef USER_NET
            case T_TUNNEL: on_tunnel(); break;
#else
            case T_RAW4: if (raw4 >= 0) on_raw(0); break;
            case T_RAW6: if (raw6 >= 0) on_raw(1); break;
            case T_CTL: if (ctl >= 0) on_ctl(); break;
#endif
            case T_LISTEN: on_connect(); break;
            case T_HELPER: if (helper_fd >= 0) on_helper(); break;
            case T_CLIENT: if (clients[a].fd >= 0) on_client(&clients[a]); break;
            case T_TCP: on_tcp((int)a, ev[k].events); break;
#ifdef _WIN32
            case T_NL:
                if (a && is_on) {
                    /* Right after the start this is Windows, still taking the card of
                     * before away: make it again. Later somebody disabled or removed it. */
                    int early = now - up_since < 30000, again = early && card_tries++ < 3;
                    snprintf(run_error, sizeof run_error, "the network card of Elo was removed");
                    say("%s%s", run_error, again ? ", once more" : ""), net_down();
                    if (!early) card_tries = 0;
                    if (again) usleep(500000), net_start();
                } else if (!net_check) net_check = now + 1500;
                break;
            case T_SIG: quitting = 1; break;
#else
            case T_NL: {
                char junk[8192];
                while (recv(nlmon, junk, sizeof junk, MSG_DONTWAIT) > 0) {}
                if (!net_check) net_check = now + 1500;
                break;
            }
            case T_SIG: {
                struct signalfd_siginfo si;
                while (read(sigfd, &si, sizeof si) == sizeof si) if (si.ssi_signo == SIGTERM || si.ssi_signo == SIGINT) quitting = 1;
                pid_t pid;
                while ((pid = waitpid(-1, 0, WNOHANG)) > 0) if (pid == helper_pid) helper_pid = 0;
                break;
            }
#endif
            case T_ALT: {
                uint8_t d[256];
                struct sockaddr_storage s;
                socklen_t sl = sizeof s;
                struct ep from;
                if (!pool_open || pool[b] < 0) break;
                int fd = pool[b];
                ssize_t r = recvfrom(fd, d, sizeof d, MSG_DONTWAIT, (void *)&s, &sl);
                if ((r == PROBE_LEN || r == PROBE_OLD) && d[0] == MAGIC >> 24 && !ep_from_sa(&from, &s)) on_probe(d, (int)r, &from, V_ALT, fd);
                break;
            }
            case T_TLISTEN: {
                int fd = tlisten >= 0 ? accept4(tlisten, 0, 0, SOCK_CLOEXEC | SOCK_NONBLOCK) : -1;
                int c = fd >= 0 ? tcp_slot(fd, -1) : -1;
                if (c >= 0) tcp_events(c, 0);
                break;
            }
            case T_RELAY: {
                relay_pump(&peers[a]);
                break;
            }
            }
        }
    }
    say("closing");
#ifdef _WIN32
    admin_stop();
#endif
    if (is_on) net_down();
    if (helper_closing) helper_wait(3000), helper_stop(); /* also when it was disconnected just before */
    if (save_at) save_state();
    crypto_wipe(key, 32), crypto_wipe(once, 32);
    return 0;
}
