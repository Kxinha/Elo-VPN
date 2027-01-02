/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Included by elod.c: the chat, the calls and the screens of a whole network.
 *
 * There is no centre: everybody sends to everybody else, inside the tunnel of
 * each pair, so nobody has to stay for the others to go on and no PC passes on
 * what another one said. A message counts only from a friend that is in the
 * signed list of that network. Nothing is written to the disk.
 *
 *   'G' op net[8] ...
 *     'T' key[8] text       a message; comes again until 't' key[8]
 *     'P' flags call[8] key[8] what   I am in this call, I show this screen.
 *                           Every two seconds; without flags: no longer.
 *                           Several can show theirs at once (since 0.14.0;
 *                           before it a window only sees the first one)
 *     'M' call[8] sequence[4] Opus    voice, only between those in the call
 *     'A' key[8] port[2] token[16]    let me see the screen: call this port,
 *                           say this; comes again until 'a' key[8] token[16]
 *     'F' key[8] size[8] name    a file for whoever wants it, answered like 'T'
 *                           (since 0.15.0; older ones say nothing to it)
 *     'D' key[8] port[2] token[16]    I want that file: as 'A', until 'd'
 *     'X' key[8] file[8]    the file is not there any more, answered like 'T'
 *
 * Whoever starts a call picks its number. When two people start one at the
 * same time, the smaller number stays and both are in it. */
enum { GROUP_KEEP = 500, GROUP_TRIES = 20, GROUP_SEATS = 8, GROUP_SCREENS = 16, GROUP_LOST = 10000, GROUP_RINGS = 30000, GROUP_OUTS = 200 };
/* a message, or a file of mine: on its way, everybody has it, some, nobody. A
 * file of a friend from G_WAIT on. G_GONE: whoever offered it took it back. */
enum { G_SENDING, G_SENT, G_PART, G_NONE, G_WAIT, G_GOING, G_REFUSED, G_CANCELLED, G_DONE, G_FAILED, G_GONE };
struct gitem {
    struct gitem *next;
    uint8_t key[8], from[4], state, file;
    int mine, reach;         /* reach: how many friends the offer got to */
    struct client *owner;    /* the window that has the file, or is bringing it */
    int64_t at;
    uint64_t size;
    char *path, name[NAME_MAX_LEN + 1], text[];
};
struct gout {                /* a message on its way, and who still has to say that it came */
    struct gout *next;
    uint8_t wait[MAX_PEERS / 8 + 1], who[MAX_PEERS][4];
    int left, got, missed, tries, len;
    int64_t again;
    uint8_t b[];
};
struct gtalk { struct gtalk *next; uint8_t net[8]; struct gitem *first, *last; struct gout *out; int count, outs, unread, untold; int64_t told; };
static struct gtalk *gtalks;
static struct {
    int flags, what;
    uint8_t net[8], call[8], key[8];
    struct client *owner;    /* the window that has the microphone and the screen */
    int64_t next, joined, ring_until;
} here;
static struct { uint8_t net[8], call[8]; int64_t until, next; } bell; /* rings here */
static uint8_t bell_last[8];                                          /* never twice for the same call */
static struct { int on; uint8_t net[8]; } greading[MAX_CLIENTS];
static struct gtake { struct peer *to; int64_t again; int tries; uint8_t b[36]; } gtakes[8]; /* the screens and files that I asked for, until each one answers */

static struct net *group_net(const uint8_t id[8])
{
    for (int i = 0; i < MAX_NETS; i++) if (nets[i].used && nets[i].state == N_MEMBER && !memcmp(nets[i].id, id, 8)) return &nets[i];
    return 0;
}
static int in_group(const struct net *t, const struct peer *p) { return p->used && p->group && online(p) && member(t, p->card.pub) >= 0; }
static int seated(const struct peer *p, const uint8_t net[8], int flag) { return p->used && p->seat_until > now && p->seat_flags & flag && !memcmp(p->seat_net, net, 8); }
static struct gtalk *gtalk_of(const uint8_t net[8], int make)
{
    struct gtalk *t = gtalks;
    while (t && memcmp(t->net, net, 8)) t = t->next;
    if (!t && make && (t = calloc(1, sizeof *t))) memcpy(t->net, net, 8), t->next = gtalks, gtalks = t;
    return t;
}
static int group_doing(int flag) { return !!(here.flags & flag); }
static int group_busy(void) { return group_doing(G_CALL); }

/* ------------------------------------------------------------- messages */
static void group_show(int client, const struct gtalk *t, const struct gitem *i)
{
    static const char *const names[] = {"sending", "sent", "part", "lost", "wait", "going", "refused", "cancelled", "done", "failed", "gone"};
    char l[2 * (CHAT_TEXT + CHAT_PATH) + 700];
    int n = snprintf(l, sizeof l, "group {\"net\":\"%02x%02x%02x%02x\",\"key\":\"", t->net[0], t->net[1], t->net[2], t->net[3]);
    for (int k = 0; k < 8; k++) n += snprintf(l + n, sizeof l - (size_t)n, "%02x", i->key[k]);
    n += snprintf(l + n, sizeof l - (size_t)n, "\",\"peer\":\"%02x%02x%02x%02x\",\"mine\":%s,\"at\":%lld,\"state\":\"%s\"", i->from[0], i->from[1], i->from[2], i->from[3],
                  i->mine ? "true" : "false", (long long)i->at, names[i->state]);
    if (i->file) n += snprintf(l + n, sizeof l - (size_t)n, ",\"size\":%llu,\"reach\":%d", (unsigned long long)i->size, i->reach);
    n += snprintf(l + n, sizeof l - (size_t)n, ",\"name\":\""), chat_quote(l, sizeof l, &n, i->name);
    n += snprintf(l + n, sizeof l - (size_t)n, i->file ? "\",\"file\":\"" : "\",\"text\":\""), chat_quote(l, sizeof l, &n, i->text);
    if (i->path) n += snprintf(l + n, sizeof l - (size_t)n, "\",\"path\":\""), chat_quote(l, sizeof l, &n, i->path);
    strcpy(l + n, "\"}\n");
    chat_tell(client, l);
}
static void group_all(int client) { for (struct gtalk *t = gtalks; t; t = t->next) for (struct gitem *i = t->first; i; i = i->next) group_show(client, t, i); }
static void gitem_free(struct gitem *i) { free(i->path), free(i); }
static struct gitem *group_add(struct gtalk *t, const uint8_t k8[8], const uint8_t from[4], const char *name, const char *text, int mine)
{
    struct gitem *i = calloc(1, sizeof *i + strlen(text) + 1);
    if (!i) return 0;
    memcpy(i->key, k8, 8), memcpy(i->from, from, 4), strcpy(i->text, text);
    snprintf(i->name, sizeof i->name, "%s", name);
    i->mine = mine, i->at = wall(), i->state = mine ? G_SENDING : G_SENT;
    if (t->last) t->last->next = i;
    else t->first = i;
    t->last = i;
    if (++t->count > GROUP_KEEP) {
        struct gitem *o = t->first;
        t->first = o->next, t->count--, gitem_free(o);
    }
    return i;
}
static struct gitem *group_item(struct gtalk *t, const uint8_t k8[8], const uint8_t from[4])
{
    struct gitem *i = t->first;
    while (i && (memcmp(i->key, k8, 8) || memcmp(i->from, from, 4))) i = i->next;
    return i;
}
static void group_done(struct gtalk *t, struct gout **at)
{
    struct gout *o = *at;
    struct gitem *i = group_item(t, o->b + 10, my_id);
    if (i && i->state == G_SENDING) i->state = !o->got ? G_NONE : o->left || o->missed ? G_PART : G_SENT, i->reach = o->got, group_show(-1, t, i);
    *at = o->next, t->outs--, free(o);
}
/* the oldest message that each friend still misses, so that they come in order */
static int64_t group_push(struct gtalk *t)
{
    int64_t next = now + 3600000;
    uint8_t busy[MAX_PEERS / 8 + 1] = {0};
    for (struct gout **at = &t->out; *at;) {
        struct gout *o = *at;
        int due = now >= o->again, turn = 0;
        for (int k = 0; k < MAX_PEERS && o->left; k++) if (o->wait[k / 8] >> k % 8 & 1) {
            struct peer *p = &peers[k];
            int gone = !p->used || memcmp(p->id, o->who[k], 4);
            if (gone || (!online(p) && o->tries >= 6)) { /* the others do not wait for who left */
                o->wait[k / 8] &= (uint8_t)~(1 << k % 8), o->left--, o->missed++;
                continue;
            }
            /* a friend with an older version never answers to a file: no message waits for that */
            if (o->b[1] == 'T' && busy[k / 8] >> k % 8 & 1) continue;
            if (o->b[1] == 'T') busy[k / 8] |= (uint8_t)(1 << k % 8);
            turn = 1;
            if (due && online(p)) ctl_send(p, o->b, (size_t)o->len);
        }
        if (due) o->tries += turn, o->again = now + (o->tries < 3 ? 250 : o->tries < 6 ? 500 : 900);
        if (!o->left || o->tries >= GROUP_TRIES) { group_done(t, at); continue; }
        if (o->again < next) next = o->again;
        at = &o->next;
    }
    return next;
}
/* to everybody who is there, until each one says that it came */
static const char *group_post(struct net *n, struct gtalk *t, char type, const uint8_t k8[8], const void *a, size_t an, const void *b, size_t bn)
{
    if (t->outs >= GROUP_OUTS) return "full";
    struct gout *o = calloc(1, sizeof *o + 18 + an + bn), **at = &t->out;
    if (!o) return "memory";
    for (int k = 0; k < MAX_PEERS; k++) if (in_group(n, &peers[k])) o->wait[k / 8] |= (uint8_t)(1 << k % 8), memcpy(o->who[k], peers[k].id, 4), o->left++;
    if (!o->left) return free(o), "nobody";
    o->b[0] = 'G', o->b[1] = (uint8_t)type, memcpy(o->b + 2, n->id, 8), memcpy(o->b + 10, k8, 8), memcpy(o->b + 18, a, an), o->len = 18 + (int)(an + bn);
    if (bn) memcpy(o->b + 18 + an, b, bn);
    while (*at) at = &(*at)->next;
    *at = o, t->outs++;
    return 0;
}
static const char *group_say(struct net *n, char *arg)
{
    struct gtalk *t = gtalk_of(n->id, 1);
    const char *e;
    char *w = arg;
    uint8_t k8[8];
    if (!t) return "memory";
    for (char *r = arg; *r; r++) *w++ = *r == '\\' && r[1] ? *++r == 'n' ? '\n' : *r : *r;
    *w = 0;
    text_clean(arg, CHAT_TEXT, 1);
    if (!arg[strspn(arg, " \n")]) return "empty";
    rnd(k8, 8);
    if ((e = group_post(n, t, 'T', k8, arg, strlen(arg), 0, 0))) return e;
    struct gitem *i = group_add(t, k8, my_id, my_name, arg, 1);
    if (i) group_show(-1, t, i);
    group_push(t);
    return 0;
}
static void group_tell(struct gtalk *t)
{
    struct net *n = group_net(t->net);
    char l[400], s[121];
    if (n && n->mute) t->untold = 0; /* the window still counts them */
    if (!t->untold || !t->last || !n || now < t->told) return;
    snprintf(s, sizeof s, "%s: %.*s", t->last->name, 60, t->last->text), text_clean(s, sizeof s - 1, 1);
    for (char *c = s; *c; c++) if (*c == '\n') *c = ' ';
    snprintf(l, sizeof l, "%s %02x%02x%02x%02x\t%s\t%s\n", t->last->file ? "file" : "msg", t->net[0], t->net[1], t->net[2], t->net[3], n->name, s);
    clients_event(l);
    t->untold = 0, t->told = now + 1000;
}
static void group_text(struct net *n, struct peer *p, const uint8_t *b, int len)
{
    struct gtalk *t = gtalk_of(n->id, 1);
    uint8_t ack[18] = {'G', 't'};
    char s[CHAT_TEXT + 1];
    int file = b[1] == 'F', gone = b[1] == 'X', head = 18 + 8 * file;
    if (!t || (gone ? len != 26 : len <= head || len > head + (file ? CHAT_NAME : CHAT_TEXT))) return;
    if (gone) {
        struct gitem *i = group_item(t, b + 18, p->id);
        memcpy(ack + 2, b + 2, 16), ctl_send(p, ack, sizeof ack);
        if (i && i->file && i->state != G_DONE && i->state != G_REFUSED && i->state != G_GONE) i->state = G_GONE, group_show(-1, t, i);
        return;
    }
    int again = !!group_item(t, b + 10, p->id);
    if (!again) { /* a program gone wild on the other side does not fill the memory here */
        p->group_budget += (double)(now - p->group_at) / 50, p->group_at = now;
        if (p->group_budget > 50) p->group_budget = 50;
        if (p->group_budget < 1) return;
        p->group_budget--;
    }
    memcpy(ack + 2, b + 2, 16), ctl_send(p, ack, sizeof ack);
    if (again) return;
    memcpy(s, b + head, (size_t)(len - head)), s[len - head] = 0;
    if (file) file_clean(s, CHAT_NAME);
    else text_clean(s, CHAT_TEXT, 1);
    if (!s[strspn(s, " \n")]) return;
    struct gitem *i = group_add(t, b + 10, p->id, p->card.name, s, 0);
    if (!i) return;
    if (file) i->file = 1, i->state = G_WAIT;
    for (int k = 18; k < head; k++) i->size = i->size << 8 | b[k];
    group_show(-1, t, i);
    for (int k = 0; k < MAX_CLIENTS; k++) if (greading[k].on && !memcmp(greading[k].net, t->net, 8)) return;
    if (file) clients_event("files\n"); /* independent of the sound and notice, even when muted */
    t->unread++, t->untold = 1, dirty = 1;
    group_tell(t);
}

/* ------------------------------------------------------------- files
 * One offer for everybody. Who wants it asks for a copy of its own, which goes
 * from one window to the other as between two friends. */
static struct gitem *group_file(struct gtalk *t, const char **s, const uint8_t from[4])
{
    uint8_t k8[8];
    if (unhex(s, k8, 8) != 8 || (**s && **s != ' ')) return 0;
    if (**s) ++*s;
    struct gitem *i = t ? group_item(t, k8, from) : 0;
    return i && i->file ? i : 0;
}
static const char *group_offer(struct client *c, struct net *n, const char *s)
{
    struct gtalk *t = gtalk_of(n->id, 1);
    uint8_t k8[8], z[8];
    char *e, nm[CHAT_NAME + 1];
    const char *bad;
    if (!t) return "memory";
    if (!c->watch || unhex(&s, k8, 8) != 8 || *s != ' ' || group_item(t, k8, my_id)) return "command";
    unsigned long long size = strtoull(++s, &e, 10);
    if (e == s || *e != ' ' || !e[1]) return "command";
    snprintf(nm, sizeof nm, "%s", e + 1), file_clean(nm, CHAT_NAME);
    for (int k = 0; k < 8; k++) z[k] = (uint8_t)(size >> (56 - 8 * k));
    if ((bad = group_post(n, t, 'F', k8, z, 8, nm, strlen(nm)))) return bad;
    struct gitem *i = group_add(t, k8, my_id, my_name, nm, 1);
    if (i) i->file = 1, i->size = size, i->owner = c, group_show(-1, t, i);
    group_push(t);
    return 0;
}
static void group_unoffer(struct gtalk *t, struct gitem *i)
{
    struct net *n = group_net(t->net);
    uint8_t k8[8];
    if (i->state == G_GONE) return;
    i->state = G_GONE, i->owner = 0, group_show(-1, t, i);
    for (struct gout *o = t->out; o; o = o->next) if (o->b[1] == 'F' && !memcmp(o->b + 10, i->key, 8)) o->left = 0;
    rnd(k8, 8);
    if (n) group_post(n, t, 'X', k8, i->key, 8, 0, 0);
    group_push(t);
}
/* a friend wants the file: the window that has it calls the one of the friend */
static void group_wanted(struct net *t, struct peer *p, const uint8_t *b)
{
    static uint8_t told[32][16];
    static int k_;
    struct gtalk *g = gtalk_of(t->id, 0);
    struct gitem *i = g ? group_item(g, b + 10, my_id) : 0;
    uint8_t m[34] = {'G', 'd'};
    if (!i || !i->file || !i->owner || i->state == G_GONE) {
        m[1] = 'X', memcpy(m + 2, b + 2, 8), rnd(m + 10, 8), memcpy(m + 18, b + 10, 8), ctl_send(p, m, 26);
        return;
    }
    memcpy(m + 2, b + 2, 16), memcpy(m + 18, b + 20, 16), ctl_send(p, m, sizeof m);
    for (int k = 0; k < 32; k++) if (!memcmp(told[k], b + 20, 16)) return;
    memcpy(told[k_], b + 20, 16), k_ = (k_ + 1) % 32;
    char l[128];
    int off = snprintf(l, sizeof l, "gwant %02x%02x%02x%02x %02x%02x%02x%02x ", p->id[0], p->id[1], p->id[2], p->id[3], t->id[0], t->id[1], t->id[2], t->id[3]);
    for (int k = 10; k < 18; k++) off += snprintf(l + off, sizeof l - (size_t)off, "%02x", b[k]);
    off += snprintf(l + off, sizeof l - (size_t)off, " %d ", b[18] << 8 | b[19]);
    for (int k = 20; k < 36; k++) off += snprintf(l + off, sizeof l - (size_t)off, "%02x", b[k]);
    l[off++] = '\n', l[off] = 0;
    client_send(i->owner, l);
}

/* ------------------------------------------------- who is in the call */
static int group_seats(const uint8_t net[8])
{
    int n = 0;
    for (int i = 0; i < MAX_PEERS; i++) n += seated(&peers[i], net, G_CALL);
    return n;
}
static void group_presence(const uint8_t net[8], int flags, struct peer *only)
{
    struct net *t = group_net(net);
    uint8_t b[28] = {'G', 'P'};
    memcpy(b + 2, net, 8), b[10] = (uint8_t)flags, memcpy(b + 11, here.call, 8), memcpy(b + 19, here.key, 8), b[27] = (uint8_t)here.what;
    for (int i = 0; t && i < MAX_PEERS; i++) if ((!only || only == &peers[i]) && in_group(t, &peers[i])) ctl_send(&peers[i], b, sizeof b);
}
static void group_now(void)
{
    int f = here.flags | (here.flags & G_CALL && now < here.ring_until ? G_RING : 0);
    group_presence(here.net, f, 0), here.next = now + 2000, dirty = 1;
}
static void group_hush(void) { if (bell.until) bell.until = 0, clients_event("hush\n"), dirty = 1; }
/* flags: what ends. Without them the friends notice after ten seconds. */
static void group_end(int flags, const char *why)
{
    int had = here.flags & flags;
    struct client *c = here.owner;
    if (!had) return;
    here.flags &= ~had;
    if (had & G_CALL) memset(here.call, 0, 8), here.ring_until = 0;
    if (had & G_SHARE) memset(here.key, 0, 8), here.what = 0;
    for (int i = 0; i < 3; i++) group_presence(here.net, here.flags, 0);
    dirty = 1;
    if (!here.flags) here.owner = 0;
    if (c && why && *why) {
        char l[64];
        snprintf(l, sizeof l, "gend %s %s\n", had & G_CALL ? "call" : "share", why);
        client_send(c, l);
    }
}
/* Somebody came into the call that I am in: nobody listens without the others
 * knowing it. The window writes it down; the icon plays a sound and, when that
 * group is not in front of the person, says who it is. */
static void group_joined(const struct net *t, const struct peer *p)
{
    static int64_t last[8];
    static int k_;
    char l[200];
    int seen = 0;
    if (last[k_] && now - last[k_] < 10000) return; /* a friend that comes and goes all the time is not a bell */
    last[k_] = now, k_ = (k_ + 1) % 8;
    snprintf(l, sizeof l, "joined %02x%02x%02x%02x %02x%02x%02x%02x\n", t->id[0], t->id[1], t->id[2], t->id[3], p->id[0], p->id[1], p->id[2], p->id[3]);
    chat_tell(-1, l);
    if (!tell_joined) return;
    for (int k = 0; k < MAX_CLIENTS; k++) seen |= greading[k].on && !memcmp(greading[k].net, t->id, 8);
    snprintf(l, sizeof l, "joined %d %02x%02x%02x%02x\t%s\t%s\t%d\n", !seen, t->id[0], t->id[1], t->id[2], t->id[3], p->card.name, t->name, group_seats(t->id) + 1);
    clients_event(l);
}
static void group_presence_in(struct net *t, struct peer *p, const uint8_t *b, int n)
{
    if (n < 28) return;
    int was = seated(p, t->id, G_CALL);
    int flags = b[10] & (G_CALL | G_RING | G_SHARE), mine = here.flags & G_CALL && !memcmp(here.net, t->id, 8);
    if (!(flags & G_CALL)) flags &= ~G_RING;
    /* what it says of one network does not end what it does in another one */
    if (!flags && memcmp(p->seat_net, t->id, 8)) return;
    if (flags != p->seat_flags || memcmp(p->seat_net, t->id, 8) || memcmp(p->seat_key, b + 19, 8) || p->seat_until <= now) dirty = 1;
    if (flags & G_SHARE && memcmp(p->seat_key, b + 19, 8) && memcmp(p->seat_told, b + 19, 8)) { /* a new screen */
        char l[160];
        int seen = 0;
        memcpy(p->seat_told, b + 19, 8);
        for (int k = 0; k < MAX_CLIENTS; k++) seen |= greading[k].on && !memcmp(greading[k].net, t->id, 8);
        static const char *const names[] = {"screen", "window", "screen sound", "window sound"};
        snprintf(l, sizeof l, "screen %02x%02x%02x%02x\t%s\t%s\n", t->id[0], t->id[1], t->id[2], t->id[3], t->name, names[b[27] & 3]);
        if (!seen && !t->mute && now >= p->seat_tell) clients_event(l), p->seat_tell = now + 3000;
    }
    p->seat_flags = flags, p->seat_until = now + GROUP_LOST, p->seat_what = b[27];
    memcpy(p->seat_net, t->id, 8), memcpy(p->seat_call, b + 11, 8), memcpy(p->seat_key, b + 19, 8);
    if (!(flags & G_CALL)) return;
    if (mine) {
        if (memcmp(b + 11, here.call, 8) < 0) memcpy(here.call, b + 11, 8), group_now();
        /* the last chair was taken by two at the same time */
        if (now - here.joined < 5000 && group_seats(here.net) >= GROUP_SEATS) group_end(G_CALL, "full");
        else if (!was && now - p->up_at > 3000) group_joined(t, p); /* not who was there before the way to them opened */
        return;
    }
    if (flags & G_RING && memcmp(bell_last, b + 11, 8) && !bell.until && now >= bell.next && !group_busy() && !voice.peer && !t->mute) {
        char l[96];
        memcpy(bell_last, b + 11, 8), memcpy(bell.net, t->id, 8), memcpy(bell.call, b + 11, 8);
        bell.until = now + GROUP_RINGS + 5000, bell.next = now + 5000, dirty = 1;
        snprintf(l, sizeof l, "ring %02x%02x%02x%02x\t%s\n", t->id[0], t->id[1], t->id[2], t->id[3], t->name);
        clients_event(l);
    }
}
static const char *group_call(struct client *c, struct net *t)
{
    if (!c->watch) return "command";
    if (voice.peer || here.flags & G_CALL || (here.flags && memcmp(here.net, t->id, 8))) return "busy";
    int up = 0;
    const struct peer *in = 0;
    for (int i = 0; i < MAX_PEERS; i++) {
        up += in_group(t, &peers[i]);
        if (seated(&peers[i], t->id, G_CALL) && (!in || memcmp(peers[i].seat_call, in->seat_call, 8) < 0)) in = &peers[i];
    }
    if (!up) return "nobody";
    if (group_seats(t->id) >= GROUP_SEATS) return "full";
    memcpy(here.net, t->id, 8), here.flags |= G_CALL, here.owner = c, here.joined = now;
    if (in) memcpy(here.call, in->seat_call, 8), here.ring_until = 0;
    else rnd(here.call, 8), here.ring_until = now + GROUP_RINGS;
    memcpy(bell_last, here.call, 8);
    group_hush(), group_now();
    return 0;
}

/* ---------------------------------------------------- voice and screens */
static void group_voice(struct peer *p, const uint8_t *b, int n)
{
    if (!(here.flags & G_CALL) || memcmp(here.net, b + 2, 8) || !seated(p, here.net, G_CALL) || memcmp(b + 10, p->seat_call, 8) || n <= 22 || n > 22 + VOICE_MAX || !here.owner) return;
    if (now >= p->voice_at) p->voice_at = now + 1000, p->voice_n = 0;
    if (p->voice_n++ >= 80) return;
    char l[64 + 2 * VOICE_MAX];
    int off = snprintf(l, sizeof l, "gaudio %02x%02x%02x%02x ", p->id[0], p->id[1], p->id[2], p->id[3]);
    static const char digits[] = "0123456789abcdef";
    for (int i = 18; i < n; i++) l[off++] = digits[b[i] >> 4], l[off++] = digits[b[i] & 15];
    l[off++] = '\n', l[off] = 0;
    client_send(here.owner, l);
}
static void group_frame(struct client *c, const char *s)
{
    uint8_t b[22 + VOICE_MAX] = {'G', 'M'};
    if (here.owner != c || !(here.flags & G_CALL)) return;
    memcpy(b + 2, here.net, 8), memcpy(b + 10, here.call, 8);
    int n = unhex(&s, b + 18, 4 + VOICE_MAX);
    if (n <= 4 || *s) return;
    for (int i = 0; i < MAX_PEERS; i++) if (seated(&peers[i], here.net, G_CALL) && online(&peers[i])) ctl_send(&peers[i], b, 18 + (size_t)n);
}
static void group_in(struct peer *p, const uint8_t *b, int n)
{
    struct net *t = n >= 18 ? group_net(b + 2) : 0;
    if (!t || !p->group || !online(p) || member(t, p->card.pub) < 0) return;
    if (b[1] == 'M') group_voice(p, b, n);
    else if (b[1] == 'P') group_presence_in(t, p, b, n);
    else if (b[1] == 'T' || b[1] == 'F' || b[1] == 'X') group_text(t, p, b, n);
    else if (b[1] == 'D' && n == 36) group_wanted(t, p, b);
    else if (b[1] == 't' && n == 18) {
        struct gtalk *g = gtalk_of(t->id, 0);
        int k = (int)(p - peers);
        for (struct gout *o = g ? g->out : 0; o; o = o->next) if (!memcmp(o->b + 10, b + 10, 8) && o->wait[k / 8] >> k % 8 & 1 && !memcmp(o->who[k], p->id, 4)) {
            o->wait[k / 8] &= (uint8_t)~(1 << k % 8), o->left--, o->got++, o->again = o->left ? o->again : now;
            group_push(g); /* the next one for this friend */
            break;
        }
    } else if (b[1] == 'A' && n == 36) {
        if (!(here.flags & G_SHARE) || memcmp(here.net, t->id, 8) || memcmp(here.key, b + 10, 8) || !here.owner) return group_presence(t->id, memcmp(here.net, t->id, 8) ? 0 : here.flags, p);
        uint8_t ack[34] = {'G', 'a'};
        memcpy(ack + 2, b + 2, 16), memcpy(ack + 18, b + 20, 16), ctl_send(p, ack, sizeof ack);
        if (!memcmp(p->watch_token, b + 20, 16)) return;
        memcpy(p->watch_token, b + 20, 16);
        char l[96];
        int off = snprintf(l, sizeof l, "gwatch %02x%02x%02x%02x %d ", p->id[0], p->id[1], p->id[2], p->id[3], b[18] << 8 | b[19]);
        for (int i = 20; i < 36; i++) off += snprintf(l + off, sizeof l - (size_t)off, "%02x", b[i]);
        l[off++] = '\n', l[off] = 0;
        client_send(here.owner, l);
    } else if ((b[1] == 'a' || b[1] == 'd') && n == 34) for (int i = 0; i < 8; i++) if (gtakes[i].to == p && !memcmp(gtakes[i].b + 20, b + 18, 16)) gtakes[i].to = 0;
}
/* asks for a screen ('A') or a file ('D') of a friend: "PORT TOKEN" */
static const char *group_ask(struct net *t, struct peer *p, char type, const uint8_t k8[8], const char *s)
{
    uint8_t b[36] = {'G', (uint8_t)type};
    char *e;
    long to = strtol(s, &e, 10);
    s = e + (*e == ' ');
    if (to < 1 || to > 65535 || unhex(&s, b + 20, 16) != 16 || *s) return "command";
    struct gtake *g = gtakes;
    for (int i = 0; i < 8; i++) if (!gtakes[i].to) { g = &gtakes[i]; break; } else if (gtakes[i].tries > g->tries) g = &gtakes[i];
    if (chat_door(p->id, (uint16_t)to)) return "firewall";
    memcpy(b + 2, t->id, 8), memcpy(b + 10, k8, 8), b[18] = (uint8_t)(to >> 8), b[19] = (uint8_t)to;
    memcpy(g->b, b, sizeof b), g->to = p, g->tries = 1, g->again = now + 300, ctl_send(p, b, sizeof b);
    return 0;
}
/* gsay NET TEXT | gcall NET | gdecline NET | gleave | gshare NET KEY WHAT | gunshare | gtake NET PEER KEY PORT TOKEN |
 * goffer NET KEY SIZE NAME | gunoffer NET KEY | gfetch NET PEER KEY PORT TOKEN | gdrop NET PEER KEY |
 * gfiled NET PEER KEY 0|1 | gpath NET PEER KEY WHERE (PEER: whose file it is, maybe my own) */
static const char *group_command(struct client *c, const char *what, char *arg)
{
    if (!strcmp(what, "gleave")) {
        if (here.owner == c) group_end(G_CALL, 0);
        return 0;
    }
    if (!strcmp(what, "gunshare")) {
        if (here.owner == c) group_end(G_SHARE, 0);
        return 0;
    }
    struct net *t = net_by_id(arg);
    char *rest = strchr(arg, ' ');
    rest = rest ? rest + 1 : arg + strlen(arg);
    if (!t || t->state != N_MEMBER) return "unknown";
    if (!is_on) return "off";
    if (!strcmp(what, "gsay")) return group_say(t, rest);
    if (!strcmp(what, "gcall")) return group_call(c, t);
    if (!strcmp(what, "gdecline")) {
        if (!memcmp(bell.net, t->id, 8)) group_hush();
        return 0;
    }
    const char *s = rest;
    if (!strcmp(what, "gshare")) {
        uint8_t k8[8];
        if (!c->watch || strlen(s) != 18 || unhex(&s, k8, 8) != 8 || *s != ' ' || s[1] < '0' || s[1] > '3') return "command";
        if (here.flags & G_SHARE && here.owner == c && !memcmp(here.net, t->id, 8) && !memcmp(here.key, k8, 8)) return here.what = s[1] - '0', group_now(), (const char *)0; // the same one, now a window or with sound
        if (here.flags & G_SHARE || (here.flags && (memcmp(here.net, t->id, 8) || here.owner != c))) return "busy";
        memcpy(here.net, t->id, 8), memcpy(here.key, k8, 8), here.what = s[1] - '0', here.flags |= G_SHARE, here.owner = c;
        for (int i = 0; i < MAX_PEERS; i++) memset(peers[i].watch_token, 0, 16);
        group_now();
        return 0;
    }
    if (!strcmp(what, "gtake")) {
        char *k = strchr(rest, ' ');
        if (!k) return "command";
        *k++ = 0;
        struct peer *p = peer_find(rest);
        uint8_t k8[8];
        s = k;
        if (!p || !seated(p, t->id, G_SHARE)) return "gone";
        if (unhex(&s, k8, 8) != 8 || *s != ' ') return "command";
        return memcmp(k8, p->seat_key, 8) ? "gone" : group_ask(t, p, 'A', k8, s + 1);
    }
    if (!strcmp(what, "goffer")) return group_offer(c, t, s);
    struct gtalk *g = gtalk_of(t->id, 0);
    if (!strcmp(what, "gunoffer")) {
        struct gitem *i = group_file(g, &s, my_id);
        return i ? group_unoffer(g, i), (const char *)0 : "gone";
    }
    if (!strcmp(what, "gfetch") || !strcmp(what, "gdrop") || !strcmp(what, "gfiled") || !strcmp(what, "gpath")) {
        uint8_t from[4];
        if (unhex(&s, from, 4) != 4 || *s != ' ') return "command";
        s++;
        struct gitem *i = group_file(g, &s, from);
        if (!i) return "gone";
        if (!strcmp(what, "gpath")) {
            if (!chat_path(&i->path, s)) return "command";
        } else if (i->mine) return "gone";
        else if (!strcmp(what, "gdrop")) {
            if (i->state != G_WAIT && i->state != G_GOING) return 0;
            i->state = i->state == G_WAIT ? G_REFUSED : G_CANCELLED, i->owner = 0;
        } else if (!strcmp(what, "gfiled")) {
            if (i->state != G_GOING) return 0;
            i->state = *s == '1' ? G_DONE : G_FAILED, i->owner = 0;
        } else {
            struct peer *p = 0;
            for (int k = 0; k < MAX_PEERS; k++) if (peers[k].used && !memcmp(peers[k].id, from, 4)) p = &peers[k];
            if (i->state != G_WAIT && i->state != G_CANCELLED && i->state != G_FAILED) return "gone";
            if (!p || !in_group(t, p)) return "not_up";
            const char *e = group_ask(t, p, 'D', i->key, s);
            if (e) return e;
            i->state = G_GOING, i->owner = c;
        }
        group_show(-1, g, i);
        return 0;
    }
    return "command";
}
static void group_reading(int client, const struct net *t)
{
    greading[client].on = !!t;
    if (!t) return;
    memcpy(greading[client].net, t->id, 8);
    struct gtalk *g = gtalk_of(t->id, 0);
    if (g && g->unread) g->unread = g->untold = 0, dirty = 1;
}
static void group_client_gone(struct client *c)
{
    greading[c - clients].on = 0;
    if (here.owner == c) here.owner = 0, group_end(G_CALL | G_SHARE, 0);
    for (struct gtalk *t = gtalks; t; t = t->next) for (struct gitem *i = t->first; i; i = i->next) if (i->owner == c) {
        if (i->mine) group_unoffer(t, i);
        else i->state = G_CANCELLED, i->owner = 0, group_show(-1, t, i);
    }
}
static void group_peer_gone(struct peer *p)
{
    if (p->seat_flags) p->seat_flags = 0, p->seat_until = 0, dirty = 1;
    for (int i = 0; i < 8; i++) if (gtakes[i].to == p) gtakes[i].to = 0;
}
static void gtalk_free(struct gtalk **at)
{
    struct gtalk *t = *at;
    *at = t->next;
    for (struct gitem *i = t->first, *n; i; i = n) n = i->next, gitem_free(i);
    for (struct gout *o = t->out, *n; o; o = n) n = o->next, free(o);
    free(t);
}
/* what the state says of the group of a network; b has room */
static int group_status(const struct net *t, char *b, size_t cap)
{
    struct gtalk *g = gtalk_of(t->id, 0);
    int in = here.flags & G_CALL && !memcmp(here.net, t->id, 8), can = 0, first = 1, n;
    for (int i = 0; i < MAX_PEERS; i++) can += in_group(t, &peers[i]);
    n = snprintf(b, cap, ",\"unread\":%d,\"group\":{\"can\":%d,\"in\":%s,\"ring\":%s,\"for\":%lld,\"who\":[", g ? g->unread : 0, can, in ? "true" : "false",
                 bell.until && !memcmp(bell.net, t->id, 8) ? "true" : "false", in ? (long long)(now - here.joined) / 1000 : 0LL);
    for (int i = 0; i < MAX_PEERS && n < (int)cap - 200; i++) if (seated(&peers[i], t->id, G_CALL))
        n += snprintf(b + n, cap - (size_t)n, "%s\"%02x%02x%02x%02x\"", first ? "" : ",", peers[i].id[0], peers[i].id[1], peers[i].id[2], peers[i].id[3]), first = 0;
    n += snprintf(b + n, cap - (size_t)n, "],\"screens\":[");
    for (int i = 0, k = 0; i < MAX_PEERS && k < GROUP_SCREENS && n < (int)cap - 200; i++) if (seated(&peers[i], t->id, G_SHARE)) {
        const struct peer *p = &peers[i];
        n += snprintf(b + n, cap - (size_t)n, "%s{\"peer\":\"%02x%02x%02x%02x\",\"key\":\"", k++ ? "," : "", p->id[0], p->id[1], p->id[2], p->id[3]);
        for (int h = 0; h < 8; h++) n += snprintf(b + n, cap - (size_t)n, "%02x", p->seat_key[h]);
        n += snprintf(b + n, cap - (size_t)n, "\",\"what\":%d}", p->seat_what & 3);
    }
    return n + snprintf(b + n, cap - (size_t)n, "]}");
}
static int64_t group_tick(void)
{
    int64_t next = now + 3600000;
    for (struct gtalk **at = &gtalks; *at;) {
        struct gtalk *t = *at;
        int there = 0;
        for (int i = 0; i < MAX_NETS; i++) there |= nets[i].used && !memcmp(nets[i].id, t->net, 8);
        if (!there) { gtalk_free(at); continue; }
        int64_t w = group_push(t);
        if (w < next) next = w;
        if (t->untold) {
            group_tell(t);
            if (t->untold && t->told < next) next = t->told;
        }
        at = &t->next;
    }
    int ringing = 0;
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].used && peers[i].seat_flags) {
        struct peer *p = &peers[i];
        if (p->seat_until <= now) { p->seat_flags = 0, dirty = 1; continue; }
        if (p->seat_until < next) next = p->seat_until;
        if (p->seat_flags & G_RING && !memcmp(p->seat_net, bell.net, 8)) ringing = 1;
    }
    if (bell.until && (!ringing || now >= bell.until || voice.peer)) group_hush();
    if (bell.until && bell.until < next) next = bell.until;
    if (here.flags) {
        if (!is_on || !group_net(here.net)) group_end(G_CALL | G_SHARE, "lost");
        else if (now >= here.next) group_now();
        if (here.flags && here.next < next) next = here.next;
    }
    for (struct gtake *g = gtakes; g < gtakes + 8; g++) if (g->to) {
        if (g->tries >= 15) { g->to = 0; continue; }
        if (now >= g->again) ctl_send(g->to, g->b, sizeof g->b), g->tries++, g->again = now + 400;
        if (g->again < next) next = g->again;
    }
    return next;
}
