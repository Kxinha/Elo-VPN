/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* When a friend that comes online is announced, with a clock of its own. */
#define main elod_main
#include "../src/elod.c"
#undef main
static int bad, tv[2];
static char said[4096];
static const char *run(int64_t ms) /* what the tray hears while that time goes by */
{
    int64_t end = now + ms;
    *said = 0;
    while (now < end) {
        int64_t next = online_tick();
        now = next < end ? next > now ? next : now + 1 : end;
        if (now == end) online_tick();
    }
    ssize_t n = recv(tv[1], said, sizeof said - 1, MSG_DONTWAIT);
    said[n > 0 ? n : 0] = 0;
    return said;
}
static void ok(const char *what, int v) { bad += !v, printf("%s online: %s  %s\n", v ? "PASS" : "FAIL", what, *said ? said : "-"); }
static void up(int i) { peers[i].state = S_UP, friend_up(&peers[i]); }
static void lost(int i) { peers[i].state = S_SEARCH, peers[i].seen_up = now; }
/* The friend q says something that only it can sign: over the friend f of both, or straight to this port. */
static void word(struct peer *q, struct peer *f)
{
    uint8_t b[5 + PROBE_LEN] = {'w'}, *m = b + 5;
    struct ep e;
    memcpy(b + 1, q->id, 4), memcpy(m, (uint8_t[5]){MAGIC >> 24, MAGIC >> 16 & 255, MAGIC >> 8 & 255, MAGIC & 255, f ? 6 : 1}, 5), memcpy(m + 8, q->id, 4);
    memcpy(m + 40, my_ver, 3), crypto_blake2b_keyed(m + 44, 16, q->kw, 32, m, 44), crypto_blake2b_keyed(m + 60, 16, q->kp, 32, m, 60);
    if (f) meet_in(f, b);
    else ep_parse(&e, "192.0.2.30", 40000), on_probe(m, PROBE_LEN, &e, V_RAW, 0);
}
static int64_t t0;
static void gone(struct peer *q) { q->met = q->heard = 0, q->bye = q->moving = 0, q->state = S_UP, search(q, 120000), t0 = now; } /* the connection was lost just now, and nobody heard of the friend */
static int says(const struct peer *q, int64_t ms, const char *what) { return now = t0 + ms, !strcmp(hint(q), what); }
int main(void)
{
    for (int i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    socketpair(AF_UNIX, SOCK_STREAM, 0, tv), clients[0].fd = tv[0], clients[0].tray = 1;
    now = 5000000;
    struct net *t = &nets[0];
    t->used = 1, t->state = N_MEMBER, t->n = 5, strcpy(t->name, "Friday");
    for (int i = 0; i < 5; i++) {
        memset(t->m[i], i + 2, 32), memset(peers[i].card.pub, i + 2, 32), memset(peers[i].id, i + 1, 4);
        peers[i].used = 1, snprintf(peers[i].card.name, NAME_MAX_LEN, "p%d", i);
    }
    run(1000), is_on = have4 = 1, run(3000), up(0), up(1), ok("quiet after connecting", !*run(5000));
    run(60000), up(2), ok("one", !strcmp(run(5000), "online 1 1 03030303\tp2\tFriday\n"));
    lost(2), run(90000), up(2), ok("back within two minutes: nothing", !*run(5000));
    lost(2), run(130000), up(2), ok("back later: again", !!*run(5000));
    for (int i = 0; i < 5; i++) lost(i);
    run(200000);
    for (int i = 0; i < 5; i++) up(i), run(200);
    ok("five in a moment: one notice", !strcmp(run(9000), "online 1 5 05050505\tp0, p1, p2…\t\n"));
    lost(3), run(200000), up(3), run(300), lost(3), ok("gone before it was said: nothing", !*run(5000));
    have4 = 0, run(1000), lost(4), run(200000), have4 = 1, run(1000), up(4), ok("quiet after the Internet came back", !*run(5000));
    run(100000), lost(4), now += 3600000, online_tick(), up(4), ok("quiet after this PC slept", !*run(5000));
    run(100000), lost(4), run(130000), tell_online = 0, up(4), ok("turned off: only for the sound", !strcmp(run(5000), "online 0 1 05050505\tp4\tFriday\n"));
    tell_online = 1, t->mute = 1, run(100000), lost(4), run(130000), up(4), ok("a network without notices", !*run(5000));
    struct net *o = &nets[1];
    o->used = 1, o->state = N_MEMBER, o->n = 1, strcpy(o->name, "Work"), memcpy(o->m[0], peers[4].card.pub, 32);
    run(100000), lost(4), lost(3), run(130000), up(4), up(3), ok("who is in another one too: with its name", !strcmp(run(5000), "online 1 1 05050505\tp4\tWork\n"));
    o->used = t->mute = 0;
    is_on = 0, run(1000), is_on = 1, run(1000), lost(1), run(20000), up(1), ok("quiet after connecting again", !*run(5000));
    /* every friend shows a screen: the state has room for them */
    char g[2400];
    for (int i = 0; i < MAX_PEERS; i++) peers[i].used = 1, peers[i].seat_flags = G_SHARE | (i < 8 ? G_CALL : 0), peers[i].seat_until = now + 9999, memcpy(peers[i].seat_net, t->id, 8);
    *said = 0;
    int n = group_status(t, g, sizeof g), k = 0;
    for (char *c = g; (c = strstr(c, "\"key\"")); c++) k++;
    ok("sixteen screens at most in the state, and it fits", n < (int)sizeof g && (int)strlen(g) == n && k == GROUP_SCREENS && !strcmp(g + n - 2, "]}"));
    /* Properties follow the tunnel, not the last attempted address. */
    struct peer *p = &peers[0];
    port = 28000, p->state = S_UP, p->cur_kind = K_MAPPED;
    ep_parse(&p->cur, "192.0.2.20", 40000), p->w_ep = p->cur;
    ep_parse(&mapped, "192.0.2.10", 32100), strcpy(map_how, "PCP");
    struct path_info path = path_info(p);
    ok("mapped destination alone says nothing about our router", !strcmp(path.method, "mapped") && !*path.mapping);
    p->outside = mapped, p->cur_kind = K_PREDICT, path = path_info(p);
    ok("predicted port and matching local mapping", !strcmp(path.method, "predict") && !strcmp(path.mapping, "PCP") && path.observed == 32100);
    p->alt = 42000, p->alt_ep = p->cur, path = path_info(p);
    ok("alternate port", path.local == 42000 && path.remote == 40000 && !strcmp(path.method, "multi"));
    p->w_ep.port++, path = path_info(p);
    ok("roaming clears old method and ports", !strcmp(path.method, "roam") && path.local == port && path.remote == 40001 && !path.observed && !*path.mapping);
    ep_parse(&p->w_ep, "2001:db8::1", 500), path = path_info(p);
    ok("IPv6 port 500", !strcmp(path.method, "ipv6-500") && path.remote == 500);
    p->state = S_TRY, p->moving = 1, path = path_info(p);
    ok("unconfirmed path has no ports", !strcmp(path.method, "checking") && !path.local && !path.remote);
    /* What the list says while a friend is not connected: that it tries, and
     * then how it ended. That it could not connect only when the friend was heard. */
    struct peer *q = &peers[1], *f = &peers[2];
    for (int i = 1; i < 3; i++) peers[i].admitted = 1, peers[i].card.flags = 0, memset(peers[i].kp, i + 9, 32);
    p->state = S_UP, p->moving = 0, f->state = S_UP, ready = 1, hard = udp_dead = 0, *said = 0;
    gone(q), ok("nobody heard of the friend: offline after 30 s", says(q, 29900, "connecting") && says(q, 30000, "waiting") && says(q, 3600000, "waiting"));
    confirm_retry(q, TRIED_UDP | GOT_ANSWER);
    ok("a confirmation resumes probes without claiming the friend is online", !there(q) && !online(q) && q->next_ping == now && q->burst == now + 120000);
    ok("a UDP reply gives the direct path its normal turn", !q->retry_until);
    confirm_retry(q, TRIED_UDP);
    ok("unanswered UDP schedules a synchronized retry", q->retry_until == now + 120000 && !q->next_tcp);
    q->retry_until = 0, q->state = S_TRY, confirm_retry(q, TRIED_TCP);
    ok("a confirmation leaves a handshake in progress alone", q->state == S_TRY && !q->retry_until);
    q->state = S_UP, confirm_retry(q, TRIED_TCP);
    ok("a confirmation leaves a working tunnel alone", q->state == S_UP && !q->retry_until);
    gone(q), now += 8000, word(q, f);
    ok("a friend of both brought its word: could not connect, after 45 s", says(q, 30000, "connecting") && says(q, 44900, "connecting") && says(q, 45000, "no_way"));
    ok("no word for 90 s: offline", says(q, 97900, "no_way") && says(q, 98000, "waiting"));
    gone(q), now += 20000, word(q, 0);
    ok("it knocks here, and nothing gets back to it: the same", says(q, 44900, "connecting") && says(q, 45000, "no_way"));
    gone(q), now += 3600000, t0 = now, word(q, f);
    ok("it opens Elo an hour later: trying again, from then on", says(q, 100, "connecting") && says(q, 44900, "connecting") && says(q, 45000, "no_way"));
    gone(q), now += 700000, word(q, f);
    ok("after 10 minutes they ask each other every 10: it does not change meanwhile", says(q, 1300000, "no_way") && says(q, 1330000, "waiting"));
    hard = 1, q->card.flags = F_HARD, gone(q), now += 8000, word(q, f);
    ok("two hard NATs have a line of their own", says(q, 29900, "connecting") && says(q, 30000, "both_hard"));
    hard = 0, q->card.flags = F_NOUDP, gone(q);
    ok("UDP is blocked over there, and nobody heard of it", says(q, 30000, "blocked"));
    gone(q), now += 8000, word(q, f), ok("UDP is blocked, and TCP did not do it either", says(q, 44900, "connecting") && says(q, 45000, "no_way"));
    q->card.flags = 0, gone(q), q->state = S_TRY;
    ok("a way that answered has its time", says(q, 100000, "connecting"));
    gone(q), now += 20000, word(q, 0), q->state = S_TRY, now += 12000, search(q, 60000), word(q, 0);
    ok("it answered and did not work: the clock goes on", says(q, 44900, "connecting") && says(q, 45000, "no_way"));
    gone(q), now += 3600000, t0 = now, q->state = S_TRY, q->moving = 1, search(q, 60000);
    ok("lost while it changed ways: trying again", says(q, 100, "connecting") && says(q, 29900, "connecting") && says(q, 30000, "waiting"));
    /* Two PCs that cannot talk to each other have to search in the same moment.
     * One lost the other long ago, and the other just opened Elo. */
    static const struct { int64_t gone, most; } since[] = {{40000, 120000}, {3000000, 120000}, {4000000, 240000}, {80000000, 240000}, {90000000, 480000}, {900000000, 480000}};
    static const uint8_t low[4] = {0x41, 0x7f, 0x2c, 0x50}, high[4] = {0x8c, 0x2b, 0x0f, 0x26};
    int alone = 0, slow = 0, wrong = 0, busy = 0;
    q->met = 0, now = 2000000000, *said = 0;
    for (size_t i = 0; i < sizeof since / sizeof *since; i++) for (int64_t t = 1798670000000, last = t; t < 1798670000000 + 7200000; t += 500) {
        memcpy(my_id, low, 4), memcpy(q->id, high, 4), q->since = now - since[i].gone;
        strcpy(q->ver, i & 1 ? "0.25.3" : "0.25.1");
        int64_t a = window(q, 0, t), then = a < 0 ? window(q, 0, t - a) : 0;
        memcpy(my_id, high, 4), memcpy(q->id, low, 4), q->since = now - 40000;
        int64_t b = window(q, 1, t);
        if (a >= 0 && b < 0) alone++;
        if (a >= 0) busy++, last = t;
        if (t - last > since[i].most) slow++;
        if (then < 0) wrong++;
    }
    ok("the turns of who waits are also turns of who comes back", !alone);
    ok("two minutes at most, four after an hour, eight after a day", !slow);
    ok("the next turn is when it says", !wrong);
    ok("and most of the time it is quiet", busy < 6 * 14400 / 8);
    int64_t half = 1798670420000; /* in a minute in ten, and the moment of these two is over */
    q->since = now - 4000000, ok("the minute in ten only for an older Elo, or one that is not known", (strcpy(q->ver, "0.25.2"), !window(q, 0, half)) && (strcpy(q->ver, "0.26.0"), window(q, 0, half) < 0) && (strcpy(q->ver, "1.0.0"), window(q, 0, half) < 0) && (*q->ver = 0, !window(q, 0, half)));
    /* with many away they take turns: so many at once and no more, and nobody is forgotten, also when only one minute in ten counts */
    for (int i = 0; i < 40; i++) peers[i].used = 1, peers[i].state = S_SEARCH, peers[i].bridge = 0;
    int most = 0, dry = 0, few = 0;
    for (int h = 0; h < 2; h++) for (hard = h, away = 1; away <= 40; away++) for (int step = 1; step <= 10; step += 9) {
        int had[40] = {0}, groups = (away + (h ? 2 : 7)) / (h ? 3 : 8);
        for (int m = 0; m < 400; m++) {
            int64_t t = 1798670400000 + 60000LL * m * step + 1234, n = 0;
            for (int i = 0; i < away; i++) {
                int64_t w = ports_wait(&peers[i], t);
                if (!w) n++, had[i]++;
                else if (w != 60000 - 1234) dry++;
            }
            if (n > most) most = (int)n;
            if (!n) dry++;
        }
        for (int i = 0; i < away; i++) if (had[i] < 400 / groups * 2 / 3) few++;
    }
    ok("never the ports for more than eight friends at once", most == 8);
    ok("and there is never a minute without", !dry);
    ok("every friend gets its turns", !few);
    hard = away = 0;
    for (int i = 5; i < 40; i++) peers[i].used = 0;
    q->since = now - 1000, ok("it begins at once", !window(q, 0, half + 25000));
    /* another address of this PC, or of a friend: only what goes over IPv4 is in doubt */
    struct card was = {.n = 1}, is = {.n = 1};
    was.c[0].kind = is.c[0].kind = K_V4, ep_parse(&was.c[0].e, "5.5.5.5", 28000), ep_parse(&is.c[0].e, "5.5.5.5", 41000);
    ok("another port is not another address", public_moved(&was, &is) == 1);
    ep_parse(&is.c[0].e, "5.5.5.77", 28000), ok("another address is", public_moved(&was, &is) == 2);
    is.n = 0, ok("no address says nothing", !public_moved(&was, &is));
    q->state = S_UP, q->doubt = 0, q->bridge = q->over_tcp = 0, ep_parse(&q->cur, "2001:db8::2", 40000), way_doubt(q);
    int six = !q->doubt;
    ep_parse(&q->cur, "192.168.1.9", 40000), way_doubt(q), six &= !q->doubt, ep_parse(&q->cur, "6.6.6.6", 40000), way_doubt(q);
    ok("IPv6 and the network at home go on, IPv4 has to prove itself", six && q->doubt == now + PROOF);
    q->doubt = 0, q->state = S_SEARCH;
    /* the longest state there can be: everybody over a relay, with long names and every way tried */
    static struct photo face;
    memset(face.hex, 'f', 32);
    for (int i = 0; i < MAX_PEERS; i++) {
        struct peer *x = &peers[i];
        x->used = x->in6 = x->admitted = x->voice = x->chat = x->screen = x->knows = 1, x->photo = &face, x->state = S_UP, x->bridge = 1 + (i ? 0 : 1), x->tried = ~0u, x->ms = 99999, x->up_at = -(1ll << 40);
        x->rx = x->tx = ~0ull, x->ip = 0xc0a8ffff, x->w_hs = 1, x->card.flags = F_NOUDP, x->card.n = 0;
        memset(x->card.name, '"', NAME_MAX_LEN), x->card.name[NAME_MAX_LEN] = 0, memset(x->ver, '9', sizeof x->ver - 1);
    }
    const char *all = status();
    size_t len = strlen(all);
    int open = 0;
    for (const char *c = all; *c; c++) open += (*c == '{') - (*c == '}');
    printf("%zu bytes for each friend\n", len / MAX_PEERS);
    ok("the longest state is whole", !open && !strcmp(all + len - 4, "}]}\n"));
    ok("the ways in the order of their turns", !!strstr(all, "\"tried\":[\"lan\",\"router\",\"ipv6\",\"ipv6-500\",\"punch\",\"mapped\",\"predict\",\"ports\",\"tcp\"],\"answered\":true"));
    return bad;
}
