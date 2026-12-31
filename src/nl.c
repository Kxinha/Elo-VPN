/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* nl.c: the few netlink requests Elo needs, without libmnl or the ip and wg
 * programs. The kernel does all the heavy work: WireGuard encrypts, VXLAN
 * turns the tunnel into a network where broadcasts also work. With USER_NET
 * tunnel.c does that, and only the way through the router comes from here. */
#include "elo.h"
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <linux/fib_rules.h>
#include <linux/genetlink.h>
#include <linux/if_link.h>
#include <linux/neighbour.h>
#include <linux/rtnetlink.h>
#include <linux/wireguard.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static int rt = -1;
static uint32_t seq;
static union { struct nlmsghdr h; uint8_t b[2048]; } m;

static void begin(int type, int flags, const void *hdr, int n)
{
    memset(&m, 0, sizeof m);
    m.h.nlmsg_type = (uint16_t)type;
    m.h.nlmsg_flags = (uint16_t)(NLM_F_REQUEST | flags);
    m.h.nlmsg_seq = ++seq;
    memcpy(NLMSG_DATA(&m.h), hdr, (size_t)n);
    m.h.nlmsg_len = NLMSG_SPACE(n);
}
static struct nlattr *put(int type, const void *d, int n)
{
    struct nlattr *a = (void *)(m.b + m.h.nlmsg_len);
    if (m.h.nlmsg_len + (unsigned)NLA_ALIGN(NLA_HDRLEN + n) > sizeof m.b) return a; /* never happens */
    a->nla_type = (uint16_t)type;
    a->nla_len = (uint16_t)(NLA_HDRLEN + n);
    if (n) memcpy((uint8_t *)a + NLA_HDRLEN, d, (size_t)n);
    m.h.nlmsg_len += (unsigned)NLA_ALIGN(a->nla_len);
    return a;
}
static void put8(int t, uint8_t v) { put(t, &v, 1); }
static void put32(int t, uint32_t v) { put(t, &v, 4); }

/* Sends what was built; each answer goes to cb. Returns 0 or -errno. */
static int talk(int fd, void (*cb)(struct nlmsghdr *, void *), void *arg)
{
    uint32_t want = m.h.nlmsg_seq;
    uint8_t small[4096] __attribute__((aligned(8)));
    if (!cb) m.h.nlmsg_flags |= NLM_F_ACK;
    if (send(fd, &m, m.h.nlmsg_len, 0) < 0) return -errno;
    for (;;) {
        /* a WireGuard dump comes in parts of up to a page or two */
        ssize_t need = recv(fd, 0, 0, MSG_PEEK | MSG_TRUNC);
        if (need < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        uint8_t big[need > (ssize_t)sizeof small ? need : 1] __attribute__((aligned(8)));
        uint8_t *b = need > (ssize_t)sizeof small ? big : small;
        ssize_t n = recv(fd, b, need > (ssize_t)sizeof small ? (size_t)need : sizeof small, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        for (struct nlmsghdr *h = (void *)b; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
            if (h->nlmsg_seq != want) continue;
            if (h->nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(h))->error;
            if (h->nlmsg_type == NLMSG_DONE) return 0;
            if (cb) cb(h, arg);
            if (!(h->nlmsg_flags & NLM_F_MULTI) && cb) return 0;
        }
    }
}
#define EACH(a, p, len) \
    for (struct nlattr *a = (void *)(p); (uint8_t *)a + NLA_HDRLEN <= (uint8_t *)(p) + (len) && \
         a->nla_len >= NLA_HDRLEN && (uint8_t *)a + a->nla_len <= (uint8_t *)(p) + (len); \
         a = (void *)((uint8_t *)a + NLA_ALIGN(a->nla_len)))
#define ADATA(a) ((void *)((uint8_t *)(a) + NLA_HDRLEN))
#define ALEN(a) ((int)(a)->nla_len - NLA_HDRLEN)
#define ATYPE(a) ((a)->nla_type & NLA_TYPE_MASK)

static int open_one(int proto)
{
    struct sockaddr_nl a = {.nl_family = AF_NETLINK};
    struct timeval tv = {3, 0};
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, proto);
    if (fd < 0) return -1;
    if (bind(fd, (void *)&a, sizeof a) < 0) {
        close(fd);
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

/* ------------------------------------------------- through the router */
/* The routes of the system stay as they are. A rule of its own sends only the
 * packets of Elo for that PC to a table that knows nothing but the router. */
#define GATE_TABLE 47710
#define GATE_PRIO 4771
int gate_find(const struct ep *local, struct gate *g)
{
    struct ifaddrs *all = 0;
    char name[IF_NAMESIZE] = "", l[256], dev[32];
    unsigned long to, by;
    uint32_t ip = 0;
    memset(g, 0, sizeof *g);
    if (!local->v6) memcpy(&ip, local->a, 4);
    if (!ip || getifaddrs(&all)) return -1;
    for (struct ifaddrs *i = all; i && !*name; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_netmask && i->ifa_addr->sa_family == AF_INET && ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr == ip) {
            g->mask = ntohl(((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr);
            snprintf(name, sizeof name, "%s", i->ifa_name);
        }
    freeifaddrs(all);
    FILE *f = *name ? fopen("/proc/net/route", "re") : 0;
    while (f && !g->gw && fgets(l, sizeof l, f))
        if (sscanf(l, "%31s %lx %lx", dev, &to, &by) == 3 && !to && by && !strcmp(dev, name)) g->gw = ntohl((uint32_t)by);
    if (f) fclose(f);
    g->local = ntohl(ip), g->card = if_nametoindex(name);
    if (g->gw && g->card) return 0;
    memset(g, 0, sizeof *g);
    return -1;
}
/* by the port that WireGuard sends from, or by the mark (port 0); ip 0 finds any to take away */
static int gate_rule(uint32_t ip, uint16_t port, int add)
{
    struct fib_rule_hdr r = {.family = AF_INET, .dst_len = ip ? 32 : 0, .action = FR_ACT_TO_TBL};
    begin(add ? RTM_NEWRULE : RTM_DELRULE, add ? NLM_F_CREATE | NLM_F_EXCL : 0, &r, sizeof r);
    if (ip) put32(FRA_DST, htonl(ip));
    put32(FRA_PRIORITY, GATE_PRIO), put32(FRA_TABLE, GATE_TABLE);
    if (ip && port) {
        struct fib_rule_port_range from = {port, port};
        put8(FRA_IP_PROTO, IPPROTO_UDP), put(FRA_SPORT_RANGE, &from, sizeof from);
    } else if (ip) put32(FRA_FWMARK, GATE_MARK), put32(FRA_FWMASK, ~0u);
    int e = talk(rt, 0, 0);
    return e == -EEXIST ? 0 : e;
}
static int gate_route(const struct gate *g)
{
    struct rtmsg r = {.rtm_family = AF_INET, .rtm_scope = RT_SCOPE_NOWHERE};
    if (g) r.rtm_protocol = RTPROT_STATIC, r.rtm_scope = RT_SCOPE_UNIVERSE, r.rtm_type = RTN_UNICAST;
    begin(g ? RTM_NEWROUTE : RTM_DELROUTE, g ? NLM_F_CREATE | NLM_F_REPLACE : 0, &r, sizeof r);
    put32(RTA_TABLE, GATE_TABLE);
    if (g) put32(RTA_GATEWAY, htonl(g->gw)), put32(RTA_PREFSRC, htonl(g->local)), put32(RTA_OIF, g->card);
    return talk(rt, 0, 0);
}
int gate_set(const struct gate *g, uint32_t ip, uint16_t port, int on)
{
    if (rt < 0 && (rt = open_one(NETLINK_ROUTE)) < 0) return -1;
    if (on && !gate_route(g) && !gate_rule(ip, port, 1) && !gate_rule(ip, 0, 1)) return 0;
    gate_rule(ip, port, 0), gate_rule(ip, 0, 0);
    return on ? -1 : 0;
}
void gate_clear(void)
{
    if (rt < 0 && (rt = open_one(NETLINK_ROUTE)) < 0) return;
    for (int i = 0; i < 4096 && !gate_rule(0, 0, 0); i++) {}
    gate_route(0);
}

#ifndef USER_NET
/* --------------------------------------------------- the network cards */
static int ge = -1, wg_family;
static struct nlattr *nest(int type) { return put(type | NLA_F_NESTED, 0, 0); }
static void end(struct nlattr *a) { a->nla_len = (uint16_t)(m.b + m.h.nlmsg_len - (uint8_t *)a); }
static void put16(int t, uint16_t v) { put(t, &v, 2); }
int nl_open(void)
{
    if (rt < 0) rt = open_one(NETLINK_ROUTE);
    if (ge < 0) ge = open_one(NETLINK_GENERIC);
    return rt < 0 || ge < 0 ? -errno : 0;
}
int nl_ifindex(const char *name) { return (int)if_nametoindex(name); }

int nl_link_del(const char *name)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC};
    begin(RTM_DELLINK, 0, &i, sizeof i);
    put(IFLA_IFNAME, name, (int)strlen(name) + 1);
    return talk(rt, 0, 0);
}
static void link_begin(const char *name)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC};
    begin(RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, &i, sizeof i);
    put(IFLA_IFNAME, name, (int)strlen(name) + 1);
}
int nl_link_wg(const char *name)
{
    link_begin(name);
    struct nlattr *l = nest(IFLA_LINKINFO);
    put(IFLA_INFO_KIND, "wireguard", 9);
    end(l);
    return talk(rt, 0, 0);
}
int nl_link_vxlan(const char *name, uint32_t local, const uint8_t mac[6], int under)
{
    link_begin(name);
    put(IFLA_ADDRESS, mac, 6);
    /* no automatic IPv6 address: the only one comes from the key, like the IPv4 */
    struct nlattr *sp = nest(IFLA_AF_SPEC), *v6 = nest(AF_INET6);
    put8(IFLA_INET6_ADDR_GEN_MODE, IN6_ADDR_GEN_MODE_NONE);
    end(v6), end(sp);
    struct nlattr *l = nest(IFLA_LINKINFO);
    put(IFLA_INFO_KIND, "vxlan", 5);
    struct nlattr *d = nest(IFLA_INFO_DATA);
    put32(IFLA_VXLAN_ID, 0xE10);
    put32(IFLA_VXLAN_LINK, (uint32_t)under);
    put32(IFLA_VXLAN_LOCAL, htonl(local));
    put16(IFLA_VXLAN_PORT, htons(VX_PORT));
    put8(IFLA_VXLAN_LEARNING, 0); /* who is where is fixed by key, nobody can claim it */
    end(d), end(l);
    int r = talk(rt, 0, 0);
    if (r != -EAFNOSUPPORT) return r;
    /* a system without IPv6 refuses the AF_INET6 part */
    link_begin(name);
    put(IFLA_ADDRESS, mac, 6);
    l = nest(IFLA_LINKINFO);
    put(IFLA_INFO_KIND, "vxlan", 5);
    d = nest(IFLA_INFO_DATA);
    put32(IFLA_VXLAN_ID, 0xE10);
    put32(IFLA_VXLAN_LINK, (uint32_t)under);
    put32(IFLA_VXLAN_LOCAL, htonl(local));
    put16(IFLA_VXLAN_PORT, htons(VX_PORT));
    put8(IFLA_VXLAN_LEARNING, 0);
    end(d), end(l);
    return talk(rt, 0, 0);
}
int nl_link_up(const char *name, int mtu)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC, .ifi_flags = IFF_UP, .ifi_change = IFF_UP};
    begin(RTM_NEWLINK, 0, &i, sizeof i);
    put(IFLA_IFNAME, name, (int)strlen(name) + 1);
    put32(IFLA_MTU, (uint32_t)mtu);
    return talk(rt, 0, 0);
}
int nl_addr4(int ifindex, uint32_t ip, int plen, uint32_t brd)
{
    struct ifaddrmsg a = {.ifa_family = AF_INET, .ifa_prefixlen = (uint8_t)plen, .ifa_index = (unsigned)ifindex};
    begin(RTM_NEWADDR, NLM_F_CREATE | NLM_F_REPLACE, &a, sizeof a);
    put32(IFA_LOCAL, htonl(ip));
    put32(IFA_ADDRESS, htonl(ip));
    if (brd) put32(IFA_BROADCAST, htonl(brd));
    return talk(rt, 0, 0);
}
/* from the key, so nobody else has it: no need to ask around first (NODAD) */
int nl_addr6(int ifindex, const uint8_t ip[16], int plen)
{
    struct ifaddrmsg a = {.ifa_family = AF_INET6, .ifa_prefixlen = (uint8_t)plen, .ifa_flags = IFA_F_NODAD, .ifa_index = (unsigned)ifindex};
    begin(RTM_NEWADDR, NLM_F_CREATE | NLM_F_REPLACE, &a, sizeof a);
    put(IFA_LOCAL, ip, 16);
    put(IFA_ADDRESS, ip, 16);
    return talk(rt, 0, 0);
}
int nl_neigh6(int ifindex, const uint8_t ip[16], const uint8_t mac[6], int add)
{
    struct ndmsg n = {.ndm_family = AF_INET6, .ndm_ifindex = ifindex, .ndm_state = NUD_PERMANENT};
    begin(add ? RTM_NEWNEIGH : RTM_DELNEIGH, add ? NLM_F_CREATE | NLM_F_REPLACE : 0, &n, sizeof n);
    put(NDA_DST, ip, 16);
    if (add) put(NDA_LLADDR, mac, 6);
    return talk(rt, 0, 0);
}
int nl_neigh(int ifindex, uint32_t ip, const uint8_t mac[6], int add)
{
    struct ndmsg n = {.ndm_family = AF_INET, .ndm_ifindex = ifindex, .ndm_state = NUD_PERMANENT};
    begin(add ? RTM_NEWNEIGH : RTM_DELNEIGH, add ? NLM_F_CREATE | NLM_F_REPLACE : 0, &n, sizeof n);
    put32(NDA_DST, htonl(ip));
    if (add) put(NDA_LLADDR, mac, 6);
    return talk(rt, 0, 0);
}
/* mac all zeros: where broadcasts go, one entry for each friend */
int nl_fdb(int ifindex, const uint8_t mac[6], uint32_t dst, int add)
{
    static const uint8_t zero[6];
    int all = !memcmp(mac, zero, 6);
    struct ndmsg n = {.ndm_family = AF_BRIDGE, .ndm_ifindex = ifindex,
                      .ndm_state = NUD_NOARP | NUD_PERMANENT, .ndm_flags = NTF_SELF};
    begin(add ? RTM_NEWNEIGH : RTM_DELNEIGH, add ? NLM_F_CREATE | (all ? NLM_F_APPEND : NLM_F_REPLACE) : 0, &n, sizeof n);
    put(NDA_LLADDR, mac, 6);
    put32(NDA_DST, htonl(dst));
    return talk(rt, 0, 0);
}

/* ---------------------------------------------------------- WireGuard */
static void family_cb(struct nlmsghdr *h, void *arg)
{
    uint8_t *p = (uint8_t *)NLMSG_DATA(h) + GENL_HDRLEN;
    int n = (int)h->nlmsg_len - NLMSG_HDRLEN - GENL_HDRLEN;
    EACH(a, p, n) if (ATYPE(a) == CTRL_ATTR_FAMILY_ID && ALEN(a) >= 2) memcpy(arg, ADATA(a), 2);
}
static int wg_begin(int cmd, int flags, int ifindex)
{
    if (!wg_family) {
        struct genlmsghdr g = {.cmd = CTRL_CMD_GETFAMILY, .version = 1};
        uint16_t id = 0;
        begin(GENL_ID_CTRL, 0, &g, sizeof g);
        put(CTRL_ATTR_FAMILY_NAME, WG_GENL_NAME, sizeof WG_GENL_NAME);
        int r = talk(ge, family_cb, &id);
        if (r < 0 || !id) return r < 0 ? r : -ENOENT;
        wg_family = id;
    }
    struct genlmsghdr g = {.cmd = (uint8_t)cmd, .version = WG_GENL_VERSION};
    begin(wg_family, flags, &g, sizeof g);
    put32(WGDEVICE_A_IFINDEX, (uint32_t)ifindex);
    return 0;
}
int nl_wg_device(int ifindex, const uint8_t key[32], uint16_t port)
{
    int r = wg_begin(WG_CMD_SET_DEVICE, 0, ifindex);
    if (r < 0) return r;
    put32(WGDEVICE_A_FLAGS, WGDEVICE_F_REPLACE_PEERS);
    put(WGDEVICE_A_PRIVATE_KEY, key, 32);
    put16(WGDEVICE_A_LISTEN_PORT, port);
    r = talk(ge, 0, 0);
    explicit_bzero(&m, sizeof m);
    return r;
}
int nl_wg_peer(int ifindex, const uint8_t pub[32], const struct ep *e, uint32_t allowed, int keepalive)
{
    int r = wg_begin(WG_CMD_SET_DEVICE, 0, ifindex);
    if (r < 0) return r;
    struct nlattr *ps = nest(WGDEVICE_A_PEERS), *p = nest(0);
    put(WGPEER_A_PUBLIC_KEY, pub, 32);
    if (e) {
        struct sockaddr_storage ss;
        socklen_t n = ep_sa(e, &ss);
        put(WGPEER_A_ENDPOINT, &ss, (int)n);
    }
    if (keepalive >= 0) put16(WGPEER_A_PERSISTENT_KEEPALIVE_INTERVAL, (uint16_t)keepalive);
    if (allowed) {
        put32(WGPEER_A_FLAGS, WGPEER_F_REPLACE_ALLOWEDIPS);
        if (allowed != NL_NO_ADDR) {
            struct nlattr *as = nest(WGPEER_A_ALLOWEDIPS), *a = nest(0);
            put16(WGALLOWEDIP_A_FAMILY, AF_INET);
            put32(WGALLOWEDIP_A_IPADDR, htonl(allowed));
            put8(WGALLOWEDIP_A_CIDR_MASK, 32);
            end(a), end(as);
        }
    }
    end(p), end(ps);
    return talk(ge, 0, 0);
}
int nl_wg_peer_new(int ifindex, const uint8_t pub[32], const uint8_t psk[32])
{
    int r = wg_begin(WG_CMD_SET_DEVICE, 0, ifindex);
    if (r < 0) return r;
    struct nlattr *ps = nest(WGDEVICE_A_PEERS), *p = nest(0);
    put(WGPEER_A_PUBLIC_KEY, pub, 32), put(WGPEER_A_PRESHARED_KEY, psk, 32);
    end(p), end(ps);
    r = talk(ge, 0, 0);
    explicit_bzero(&m, sizeof m);
    return r;
}
int nl_wg_peer_del(int ifindex, const uint8_t pub[32])
{
    int r = wg_begin(WG_CMD_SET_DEVICE, 0, ifindex);
    if (r < 0) return r;
    struct nlattr *ps = nest(WGDEVICE_A_PEERS), *p = nest(0);
    put(WGPEER_A_PUBLIC_KEY, pub, 32);
    put32(WGPEER_A_FLAGS, WGPEER_F_REMOVE_ME);
    end(p), end(ps);
    return talk(ge, 0, 0);
}
static void dump_cb(struct nlmsghdr *h, void *arg)
{
    wg_cb cb = *(wg_cb *)arg;
    uint8_t *p = (uint8_t *)NLMSG_DATA(h) + GENL_HDRLEN;
    int n = (int)h->nlmsg_len - NLMSG_HDRLEN - GENL_HDRLEN;
    EACH(a, p, n) if (ATYPE(a) == WGDEVICE_A_PEERS) EACH(q, ADATA(a), ALEN(a)) {
        const uint8_t *pub = 0;
        struct ep e = {0};
        int64_t hs = 0;
        uint64_t rx = 0, tx = 0;
        EACH(x, ADATA(q), ALEN(q)) switch (ATYPE(x)) {
        case WGPEER_A_PUBLIC_KEY: if (ALEN(x) == 32) pub = ADATA(x); break;
        case WGPEER_A_ENDPOINT: if (ALEN(x) >= (int)sizeof(struct sockaddr_in)) ep_from_sa(&e, ADATA(x)); break;
        case WGPEER_A_LAST_HANDSHAKE_TIME: if (ALEN(x) >= 8) memcpy(&hs, ADATA(x), 8); break;
        case WGPEER_A_RX_BYTES: if (ALEN(x) == 8) memcpy(&rx, ADATA(x), 8); break;
        case WGPEER_A_TX_BYTES: if (ALEN(x) == 8) memcpy(&tx, ADATA(x), 8); break;
        }
        if (pub) cb(pub, &e, hs, rx, tx);
    }
}
int nl_wg_dump(int ifindex, wg_cb cb)
{
    int r = wg_begin(WG_CMD_GET_DEVICE, NLM_F_DUMP, ifindex);
    return r < 0 ? r : talk(ge, dump_cb, &cb);
}
#endif
