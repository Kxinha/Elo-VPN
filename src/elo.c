/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Elo tray icon.
 *
 * A StatusNotifierItem (the tray protocol of KDE Plasma, and of GNOME with
 * the AppIndicator extension). A click opens the window; the menu connects,
 * disconnects and quits. It hears about friends from the service through a
 * socket and sleeps in ppoll() the rest of the time.
 *
 * Quit closes everything: the service stops too, and the network goes away.
 */
#include "rt.h"
#include "dbus.h"

#define ELO_VERSION "0.29.0"
#define SNI_PATH "/StatusNotifierItem"
#define MENU_PATH "/MenuBar"
#define APP_BUS "com.kxinha.Elo"
#define WATCHER "org.kde.StatusNotifierWatcher"

enum { ID_ROOT, ID_STATE, ID_STOP, ID_SEP1, ID_OPEN, ID_ON, ID_AUTO, ID_SEP2, ID_QUIT, ID_LAST = ID_QUIT };

static struct db_conn sess;
static unsigned char rep_buf[8192], sig_buf[2048];
static char sni_name[64], token[256];
static int svc = -1, net_on, n_up, n_all, busy /* 1 in a call, 2 the screen is shown, 4 a friend uses this PC, 8 a newer version is out */, autostart_on, pt, window_pid, ring_pid, look_pid, quit_wanted;
static long svc_next, quit_at;
static char svc_in[512];
static unsigned svc_len, menu_rev = 1;
static const char *sock_file = "/run/elo/elo.sock", *window_path = "/usr/lib/elo/elo-window";
static char p_auto[512], p_cfg_auto[512], self_exe[512];
#define T(en, por) (pt ? (por) : (en))

/* -------------------------------------------------------- small helpers */
static void path_join(char *out, rt_size cap, const char *a, const char *b)
{
    struct rt_sb s;
    sb_init(&s, out, cap);
    sb_add(&s, a), sb_add(&s, b);
    if (!s.ok) out[0] = 0;
}

/* mkdir -p, for ~/.config/autostart */
static void mkdir_p(const char *path)
{
    char b[512];
    rt_size n = rt_strlen(path);
    if (!n || n >= sizeof b) return;
    memcpy(b, path, n + 1);
    for (rt_size i = 1; i <= n; i++)
        if (b[i] == '/' || b[i] == 0) {
            char c = b[i];
            b[i] = 0;
            rt_mkdir(b, 0755);
            b[i] = c;
        }
}

static int read_small(const char *path, char *buf, rt_size cap)
{
    int fd = rt_open(path, RT_O_RDONLY | RT_O_CLOEXEC, 0);
    if (fd < 0) return -1;
    rt_ssize n = rt_read(fd, buf, cap - 1);
    rt_close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return (int)n;
}

static int write_file(const char *path, const char *text)
{
    char tmp[600];
    path_join(tmp, sizeof tmp, path, ".tmp");
    if (!*path || !*tmp) return -1;
    int fd = rt_open(tmp, RT_O_WRONLY | RT_O_CREAT | RT_O_TRUNC | RT_O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int r = rt_write_all(fd, text, rt_strlen(text));
    rt_close(fd);
    if (r < 0 || rt_rename(tmp, path) < 0) {
        rt_unlink(tmp);
        return -1;
    }
    return 0;
}


static int autostart_enabled(void)
{
    char b[2048];
    if (read_small(p_auto, b, sizeof b) < 0) return 0;
    for (char *p = b; *p; p++)
        if ((p == b || p[-1] == '\n') && rt_startswith(p, "Hidden=true")) return 0;
    return 1;
}
static void set_autostart(int on)
{
    if (!*p_auto) return;
    if (on) {
        char text[1024];
        struct rt_sb s;
        sb_init(&s, text, sizeof text);
        sb_add(&s, "[Desktop Entry]\nType=Application\nName=Elo\nComment=Direct network between friends\nExec=\"");
        sb_add(&s, self_exe);
        sb_add(&s, "\" --tray\nIcon=elo-vpn\nTerminal=false\nX-GNOME-Autostart-enabled=true\n");
        mkdir_p(p_cfg_auto);
        if (s.ok) write_file(p_auto, text);
    } else {
        rt_unlink(p_auto);
    }
    autostart_on = autostart_enabled();
}

/* ------------------------------------------------------------ the panel */
static const char *icon_name(void)
{
    static const char *const on[] = {"elo-vpn-online-symbolic", "elo-vpn-call-symbolic", "elo-vpn-sharing-symbolic", "elo-vpn-call-sharing-symbolic"};
    return svc < 0 || !net_on ? "elo-vpn-off-symbolic" : on[(busy & 3) | (busy & 4) >> 1]; /* who uses the PC also sees it */
}
static const char *state_text(void)
{
    static char b[200];
    struct rt_sb s;
    if (svc < 0) return T("Service not running", "Serviço parado");
    if (busy & 8) return T("Update Elo to go on", "Atualize o Elo para continuar");
    if (!net_on) return T("Disconnected", "Desconectado");
    if (!n_all) return T("Connected, no friends yet", "Conectado, nenhum amigo ainda");
    sb_init(&s, b, sizeof b);
    if (busy & 4) sb_add(&s, T("A friend is using this PC", "Um amigo está usando este PC")), sb_add(&s, " · ");
    if (busy & 2) sb_add(&s, T("Sharing your screen", "Compartilhando sua tela")), sb_add(&s, " · ");
    if (busy & 1) sb_add(&s, T("In a call", "Em chamada")), sb_add(&s, " · ");
    sb_num(&s, (unsigned long)n_up), sb_add(&s, T(" of ", " de ")), sb_num(&s, (unsigned long)n_all);
    sb_add(&s, n_all == 1 ? T(" friend online", " amigo online") : T(" friends online", " amigos online"));
    return b;
}
static void emit(const char *path, const char *iface, const char *member, const char *sig, const struct db_w *body)
{
    db_send(&sess, DB_SIGNAL, 0, 0, path, iface, member, 0, 0, sig, body);
}
static void refresh_ui(void)
{
    static const char *shown;
    struct db_w w;
    dw_init(&w, sig_buf, sizeof sig_buf);
    dw_u32(&w, ++menu_rev), dw_u32(&w, 0);
    emit(MENU_PATH, "com.canonical.dbusmenu", "LayoutUpdated", "ui", &w);
    if (icon_name() != shown) shown = icon_name(), emit(SNI_PATH, "org.kde.StatusNotifierItem", "NewIcon", "", 0);
    emit(SNI_PATH, "org.kde.StatusNotifierItem", "NewToolTip", "", 0);
}
/* the text of a notice may have markup, and names come from somebody else */
static void add_plain(struct rt_sb *s, const char *t)
{
    for (; *t; t++) {
        char one[2] = {*t, 0};
        sb_add(s, *t == '<' ? "&lt;" : *t == '>' ? "&gt;" : *t == '&' ? "&amp;" : one);
    }
}
static void notify(const char *summary, const char *text)
{
    struct db_w w;
    char b[500];
    struct rt_sb s;
    sb_init(&s, b, sizeof b), add_plain(&s, text);
    dw_init(&w, sig_buf, sizeof sig_buf);
    dw_str(&w, "Elo"), dw_u32(&w, 0), dw_str(&w, "elo-vpn"), dw_str(&w, summary), dw_str(&w, b);
    unsigned a = dw_abegin(&w, 4);
    dw_aend(&w, a, 4);
    a = dw_abegin(&w, 8);
    dw_aend(&w, a, 8);
    dw_u32(&w, (unsigned)-1);
    db_call(&sess, DB_NO_REPLY, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
            "org.freedesktop.Notifications", "Notify", "susssasa{sv}i", &w);
}
/* Messages of friends: one notice for each friend, which changes instead of
 * piling up. A click on it opens that chat. */
static struct { unsigned id, serial; char peer[9]; } notes[4];
static void notify_chat(const char *peer, const char *name, const char *text, char kind)
{
    static unsigned next;
    char b[800];
    struct rt_sb s;
    struct db_w w;
    unsigned at = 4;
    for (unsigned i = 0; i < 4; i++) if (rt_streq(notes[i].peer, peer)) at = i;
    if (at == 4) at = next++ & 3, notes[at].id = 0, path_join(notes[at].peer, sizeof notes[at].peer, peer, "");
    sb_init(&s, b, sizeof b);
    if (kind == 'f') sb_add(&s, T("Wants to send you a file: ", "Quer mandar um arquivo: "));
    if (kind == 's') text = T("Wants to show you their screen. Click to watch.", "Quer mostrar a tela para você. Clique para assistir.");
    if (kind == 'r') text = T("Wants to use this PC. Click to answer.", "Quer usar este PC. Clique para responder.");
    if (kind == 'v') text = T("Is using this PC now, as you allowed.", "Está usando este PC agora, como você permitiu.");
    if (kind == 'o') text = *text == '1' ? T("Is out of this PC, and has to ask the next time.", "Saiu deste PC e, da próxima vez, precisa pedir.") : T("Is out of this PC.", "Saiu deste PC.");
    add_plain(&s, text);
    dw_init(&w, sig_buf, sizeof sig_buf);
    dw_str(&w, "Elo"), dw_u32(&w, notes[at].id), dw_str(&w, "elo-vpn"), dw_str(&w, name), dw_str(&w, b);
    unsigned a = dw_abegin(&w, 4);
    dw_str(&w, "default"), dw_str(&w, T("Open chat", "Abrir conversa"));
    dw_aend(&w, a, 4);
    a = dw_abegin(&w, 8);
    dw_pad(&w, 8), dw_str(&w, "category"), dw_var_s(&w, "im.received");
    dw_pad(&w, 8), dw_str(&w, "suppress-sound"), dw_var_b(&w, 1); /* Elo has its own */
    dw_aend(&w, a, 8);
    dw_u32(&w, (unsigned)-1);
    notes[at].serial = db_call(&sess, 0, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                               "org.freedesktop.Notifications", "Notify", "susssasa{sv}i", &w);
}
static void register_sni(void)
{
    struct db_w w;
    dw_init(&w, sig_buf, sizeof sig_buf);
    dw_str(&w, sni_name);
    db_call(&sess, 0, WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem", "s", &w);
}
static int sync_auto(void)
{
    int v = autostart_enabled(), changed = v != autostart_on;
    autostart_on = v;
    if (changed) refresh_ui();
    return changed;
}

/* -------------------------------------------- the window program, unseen */
/* "--play SOUND": it has the sound of the system, and the settings that turn
 * them off. "--look": it asks the sites which version is the newest one. */
static int unseen(const char *how, const char *what)
{
    int pid = rt_fork();
    if (pid == 0) {
        unsigned long none = 0;
        char *args[] = {(char *)window_path, (char *)how, (char *)what, 0};
        rt_sigmask(RT_SIG_SETMASK, &none);
        rt_execve(args[0], args, rt_envp);
        rt_exit(127);
    }
    return pid;
}
static int play(const char *what) { return unseen("--play", what); }
static void hush(void)
{
    if (ring_pid > 0) rt_kill(ring_pid, RT_SIGTERM);
    ring_pid = 0;
}

/* ----------------------------------------------------------- the service */
static void svc_send(const char *line)
{
    if (svc >= 0) rt_send_nb(svc, line, rt_strlen(line));
}
static void svc_open(void)
{
    struct rt_sockaddr_un a;
    rt_size n = rt_strlen(sock_file);
    if (svc >= 0 || n >= sizeof a.sun_path) return;
    memset(&a, 0, sizeof a);
    a.sun_family = RT_AF_UNIX;
    memcpy(a.sun_path, sock_file, n);
    int fd = rt_socket_unix();
    if (fd < 0) return;
    if (rt_connect(fd, &a, (int)sizeof a) < 0) {
        rt_close(fd);
        return;
    }
    svc = fd, svc_len = 0;
    svc_send("tray\n");
}
static int number(const char **p)
{
    int v = 0;
    while (**p == ' ') (*p)++;
    while (**p >= '0' && **p <= '9' && v < 1000000) v = v * 10 + (*(*p)++ - '0');
    return v;
}
/* the parts of a line with tabs between them; returns how many there are */
static int parts(char *b, char **p, int most)
{
    int n = 1;
    p[0] = b;
    for (char *c = b; *c && n < most; c++) if (*c == '\t') *c = 0, p[n++] = c + 1;
    return n;
}
/* "SHOW N PEER, names, network": friends that came online */
static void friends_online(const char *l)
{
    char b[400], t[200], x[300], *p[3];
    struct rt_sb s, y;
    int show = number(&l), n = number(&l);
    if (*l == ' ') l++;
    path_join(b, sizeof b, l, "");
    if (parts(b, p, 3) != 3 || rt_strlen(p[0]) != 8 || n < 1) return;
    if (show) {
        sb_init(&s, t, sizeof t), sb_init(&y, x, sizeof x);
        if (n > 1) sb_num(&s, (unsigned long)n), sb_add(&s, T(" friends online", " amigos online")), sb_add(&y, p[1]);
        else {
            sb_add(&s, p[1]), sb_add(&s, T(" is online", " está online"));
            sb_add(&y, *p[2] ? T("Just connected to ", "Conectou agora na rede ") : T("Connected directly to you", "Conectado direto com você")), sb_add(&y, p[2]);
        }
        if (n > 1) notify(t, x);
        else notify_chat(p[0], t, x, 0);
    }
    play("online"); /* the window program knows whether the person wants to hear it */
}
/* "SHOW NETWORK, name, name of the network, how many": somebody came into the call */
static void friend_joined(const char *l)
{
    char b[400], t[100], x[200], *p[4];
    struct rt_sb s, y;
    int show = number(&l);
    if (*l == ' ') l++;
    path_join(b, sizeof b, l, "");
    if (parts(b, p, 4) != 4 || rt_strlen(p[0]) != 8) return;
    if (show) {
        sb_init(&s, t, sizeof t), sb_init(&y, x, sizeof x);
        sb_add(&s, p[1]), sb_add(&s, T(" joined the call", " entrou na chamada"));
        sb_add(&y, p[2]), sb_add(&y, "  ·  "), sb_add(&y, p[3]), sb_add(&y, T(" in the call", " na chamada"));
        notify_chat(p[0], t, x, 0);
    }
    play("joined");
}
static void start_window(int has_token, const char *how);
/* "msg PEER, name and text with tabs between them", and the others like it */
static int friend_says(const char *l)
{
    static const struct { const char *word; char kind; } all[] = {{"msg ", 0}, {"file ", 'f'}, {"screen ", 's'}, {"remote ", 'r'}, {"serve ", 'v'}, {"out ", 'o'}};
    for (unsigned i = 0; i < sizeof all / sizeof *all; i++) if (rt_startswith(l, all[i].word)) {
        char b[400], *p[3];
        path_join(b, sizeof b, l + rt_strlen(all[i].word), "");
        if (parts(b, p, 3) != 3 || rt_strlen(p[0]) != 8) return 1;
        notify_chat(p[0], p[1], p[2], all[i].kind), play("message");
        if (all[i].kind == 'v') start_window(0, "--serve"); /* no question for the person: a window that nobody sees lets the friend in */
        return 1;
    }
    return 0;
}
/* A newer version is out, and this one is over. While the network is still open
 * a notice is enough. When it is closed the window comes by itself, once: only
 * the update is left to do here. */
static void over(int told)
{
    static int shown;
    if (!(busy & 8)) shown = 0;
    else if (net_on && !told) notify("Elo", T("A new version is out, and this one stops connecting in a few minutes. Open Elo to update.", "Saiu uma versão nova, e esta para de se conectar em alguns minutos. Abra o Elo para atualizar."));
    else if (!net_on && !shown) shown = 1, start_window(0, 0);
}
static void svc_line(const char *l)
{
    if (rt_startswith(l, "state ")) {
        int told = busy & 8;
        l += 6;
        net_on = number(&l), n_up = number(&l), n_all = number(&l), busy = number(&l);
        refresh_ui(), over(told);
    } else if (rt_streq(l, "look")) {
        if (look_pid <= 0) look_pid = unseen("--look", 0);
    } else if (rt_streq(l, "files")) {
        start_window(0, "--files");
    } else if (rt_startswith(l, "online ")) {
        friends_online(l + 7);
    } else if (rt_startswith(l, "joined ")) {
        friend_joined(l + 7);
    } else if (rt_startswith(l, "ask ")) {
        notify(l + 4, T("Wants to join your network. Open Elo to accept.", "Quer entrar na sua rede. Abra o Elo para aceitar."));
    } else if (rt_startswith(l, "ring ") && rt_strlen(l) >= 14 && l[13] == '\t') {
        char peer[9];
        for (int i = 0; i < 8; i++) peer[i] = l[5 + i];
        peer[8] = 0;
        notify_chat(peer, l + 14, T("Incoming voice call. Click to answer or decline.", "Chamada de voz. Clique para atender ou recusar."), 0);
        hush(), ring_pid = play("ringing");
    } else if (rt_streq(l, "hush")) {
        hush();
    } else if (rt_streq(l, "err denied")) {
        notify("Elo", T("Only the person using this computer can control Elo", "Só quem está usando este computador controla o Elo"));
    } else {
        friend_says(l);
    }
}
static void svc_read(void)
{
    rt_ssize n = rt_recv(svc, svc_in + svc_len, sizeof svc_in - 1 - svc_len, RT_MSG_DONTWAIT);
    if (n == -RT_EAGAIN || n == -RT_EINTR) return;
    if (n <= 0 || svc_len + (unsigned)n >= sizeof svc_in - 1) {
        rt_close(svc), svc = -1, net_on = n_up = busy = 0;
        hush();
        svc_next = rt_clock_ms(RT_CLOCK_MONOTONIC) + 3000;
        refresh_ui();
        return;
    }
    svc_len += (unsigned)n;
    for (unsigned i = 0, from = 0;; i++) {
        if (i == svc_len) {
            memmove(svc_in, svc_in + from, svc_len - from), svc_len -= from;
            break;
        }
        if (svc_in[i] == '\n') svc_in[i] = 0, svc_line(svc_in + from), from = i + 1;
    }
}

/* ------------------------------------------------------------ the window */
static void start_window(int has_token, const char *how) /* "--serve" and "--files" stay out of sight */
{
    static char tok[300];
    if (window_pid > 0) { /* already open: it shows itself again */
        if (!how) rt_kill(window_pid, RT_SIGUSR1);
        return;
    }
    char *envp[260];
    int n = 0;
    for (char **e = rt_envp; *e && n < 257; e++)
        if (!rt_startswith(*e, "XDG_ACTIVATION_TOKEN=") || !has_token) envp[n++] = *e;
    if (has_token && *token) path_join(tok, sizeof tok, "XDG_ACTIVATION_TOKEN=", token), envp[n++] = tok;
    envp[n] = 0, token[0] = 0;
    int pid = rt_fork();
    if (pid == 0) {
        unsigned long none = 0;
        char *args[] = {(char *)window_path, (char *)how, 0};
        rt_sigmask(RT_SIG_SETMASK, &none);
        rt_execve(args[0], args, envp);
        rt_exit(127);
    }
    if (pid > 0) window_pid = pid;
}
static void open_window(int has_token) { start_window(has_token, 0); }
static void reap(void)
{
    int st, pid;
    while ((pid = rt_wait(-1, &st, RT_WNOHANG)) > 0) {
        if (pid == ring_pid) ring_pid = 0;
        if (pid == look_pid) look_pid = 0;
        if (pid != window_pid) continue;
        window_pid = 0;
        if ((st & 0x7f) == 0 && (st >> 8 & 0xff) == 10) { /* a new version was installed: go on as the new program */
            char *args[] = {self_exe, 0};
            rt_execve(self_exe, args, rt_envp);
        }
        if ((st & 0x7f) == 0 && (st >> 8 & 0xff) == 127) notify("Elo", T("The window needs Qt 6 (qt6-base)", "A janela precisa do Qt 6 (qt6-base)"));
    }
}
static void on_click(int id)
{
    switch (id) {
    case ID_STOP: svc_send("let_go\n"); break;
    case ID_OPEN: open_window(0); break;
    case ID_ON:
        if (busy & 8 && !net_on) open_window(0); /* first the update */
        else svc_send(net_on ? "off\n" : "on\n");
        break;
    case ID_AUTO: set_autostart(!autostart_on), refresh_ui(); break;
    case ID_QUIT:
        hush();
        if (window_pid > 0) rt_kill(window_pid, RT_SIGTERM);
        if (look_pid > 0) rt_kill(look_pid, RT_SIGTERM); /* its answer would call the service again */
        svc_send("quit\n");
        quit_wanted = 1, quit_at = rt_clock_ms(RT_CLOCK_MONOTONIC) + 3000;
        break;
    }
}

/* --------------------------------------------------------------- menu */
/* Writes one property value as a variant; key 0 writes them all as a{sv}. */
static int item_props(struct db_w *w, int id, const char *key)
{
    struct { const char *k; char t; const char *s; int i; } p[4];
    int n = 0;
#define SP(name, v) (p[n].k = (name), p[n].t = 's', p[n].s = (v), n++)
#define NP(name, c, v) (p[n].k = (name), p[n].t = (c), p[n].i = (v), n++)
    switch (id) {
    case ID_ROOT: SP("children-display", "submenu"); break;
    case ID_STATE: SP("label", state_text()), NP("enabled", 'b', 0); break;
    case ID_STOP: SP("label", T("End the remote access (Ctrl+F3)", "Encerrar o acesso remoto (Ctrl+F3)")), SP("icon-name", "process-stop"), NP("visible", 'b', !!(busy & 4)); break;
    case ID_SEP1: case ID_SEP2: SP("type", "separator"); break;
    case ID_OPEN: SP("label", T("Open Elo", "Abrir o Elo")), SP("icon-name", "elo-vpn"); break;
    case ID_ON:
        SP("label", net_on ? T("Disconnect", "Desconectar") : T("Connect", "Conectar"));
        SP("icon-name", net_on ? "network-disconnect" : "network-connect"), NP("enabled", 'b', svc >= 0);
        break;
    case ID_AUTO:
        SP("label", T("Start With System", "Iniciar com o sistema")), SP("toggle-type", "checkmark");
        NP("toggle-state", 'i', autostart_on);
        break;
    case ID_QUIT: SP("label", T("Quit", "Sair")), SP("icon-name", "application-exit"); break;
    default: return 0;
    }
    unsigned a = 0;
    if (!key) a = dw_abegin(w, 8);
    for (int i = 0; i < n; i++) {
        if (key && !rt_streq(key, p[i].k)) continue;
        if (!key) dw_pad(w, 8), dw_str(w, p[i].k);
        if (p[i].t == 's') dw_var_s(w, p[i].s);
        else if (p[i].t == 'i') dw_var_i(w, p[i].i);
        else dw_var_b(w, p[i].i);
        if (key) return 1;
    }
    if (key) return 0;
    dw_aend(w, a, 8);
    return 1;
}

static void put_item(struct db_w *w, int id, int children)
{
    dw_pad(w, 8);
    dw_u32(w, (unsigned)id);
    item_props(w, id, 0);
    unsigned a = dw_abegin(w, 1);
    if (id == ID_ROOT && children)
        for (int i = 1; i <= ID_LAST; i++) {
            dw_sig(w, "(ia{sv}av)");
            put_item(w, i, 0);
        }
    dw_aend(w, a, 1);
}

/* ------------------------------------------------------- introspection */
#define STD_IFACES                                                                           \
    "<interface name=\"org.freedesktop.DBus.Properties\">"                                   \
    "<method name=\"Get\"><arg type=\"s\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>" \
    "<arg type=\"v\" direction=\"out\"/></method>"                                           \
    "<method name=\"GetAll\"><arg type=\"s\" direction=\"in\"/>"                             \
    "<arg type=\"a{sv}\" direction=\"out\"/></method>"                                       \
    "<method name=\"Set\"><arg type=\"s\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>" \
    "<arg type=\"v\" direction=\"in\"/></method>"                                            \
    "<signal name=\"PropertiesChanged\"><arg type=\"s\"/><arg type=\"a{sv}\"/><arg type=\"as\"/></signal>" \
    "</interface>"                                                                           \
    "<interface name=\"org.freedesktop.DBus.Introspectable\"><method name=\"Introspect\">"   \
    "<arg type=\"s\" direction=\"out\"/></method></interface>"                               \
    "<interface name=\"org.freedesktop.DBus.Peer\"><method name=\"Ping\"/>"                  \
    "<method name=\"GetMachineId\"><arg type=\"s\" direction=\"out\"/></method></interface>"
#define XML_HEAD                                                                             \
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "      \
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n<node>"
#define P(n, t) "<property name=\"" n "\" type=\"" t "\" access=\"read\"/>"
#define XY "<arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/>"

static const char xml_root[] = XML_HEAD STD_IFACES
    "<node name=\"StatusNotifierItem\"/><node name=\"MenuBar\"/></node>";
static const char xml_sni[] = XML_HEAD STD_IFACES
    "<interface name=\"org.kde.StatusNotifierItem\">"
    P("Category", "s") P("Id", "s") P("Title", "s") P("Status", "s") P("WindowId", "i")
    P("IconThemePath", "s") P("Menu", "o") P("ItemIsMenu", "b") P("IconName", "s")
    P("IconPixmap", "a(iiay)") P("OverlayIconName", "s") P("OverlayIconPixmap", "a(iiay)")
    P("AttentionIconName", "s") P("AttentionIconPixmap", "a(iiay)") P("AttentionMovieName", "s")
    P("ToolTip", "(sa(iiay)ss)")
    "<method name=\"ContextMenu\">" XY "</method><method name=\"Activate\">" XY "</method>"
    "<method name=\"SecondaryActivate\">" XY "</method>"
    "<method name=\"Scroll\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/></method>"
    "<method name=\"ProvideXdgActivationToken\"><arg type=\"s\" direction=\"in\"/></method>"
    "<signal name=\"NewTitle\"/><signal name=\"NewIcon\"/><signal name=\"NewAttentionIcon\"/>"
    "<signal name=\"NewOverlayIcon\"/><signal name=\"NewToolTip\"/>"
    "<signal name=\"NewStatus\"><arg type=\"s\"/></signal></interface></node>";
static const char xml_menu[] = XML_HEAD STD_IFACES
    "<interface name=\"com.canonical.dbusmenu\">"
    P("Version", "u") P("TextDirection", "s") P("Status", "s") P("IconThemePath", "as")
    "<method name=\"GetLayout\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/>"
    "<arg type=\"as\" direction=\"in\"/><arg type=\"u\" direction=\"out\"/>"
    "<arg type=\"(ia{sv}av)\" direction=\"out\"/></method>"
    "<method name=\"GetGroupProperties\"><arg type=\"ai\" direction=\"in\"/>"
    "<arg type=\"as\" direction=\"in\"/><arg type=\"a(ia{sv})\" direction=\"out\"/></method>"
    "<method name=\"GetProperty\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>"
    "<arg type=\"v\" direction=\"out\"/></method>"
    "<method name=\"Event\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>"
    "<arg type=\"v\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/></method>"
    "<method name=\"EventGroup\"><arg type=\"a(isvu)\" direction=\"in\"/>"
    "<arg type=\"ai\" direction=\"out\"/></method>"
    "<method name=\"AboutToShow\"><arg type=\"i\" direction=\"in\"/>"
    "<arg type=\"b\" direction=\"out\"/></method>"
    "<method name=\"AboutToShowGroup\"><arg type=\"ai\" direction=\"in\"/>"
    "<arg type=\"ai\" direction=\"out\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<signal name=\"ItemsPropertiesUpdated\"><arg type=\"a(ia{sv})\"/><arg type=\"a(ia{sv}as)\"/></signal>"
    "<signal name=\"LayoutUpdated\"><arg type=\"u\"/><arg type=\"i\"/></signal>"
    "<signal name=\"ItemActivationRequested\"><arg type=\"i\"/><arg type=\"u\"/></signal>"
    "</interface></node>";

/* ---------------------------------------------------------- properties */
static const char *const sni_props[] = {
    "Category", "Id", "Title", "Status", "WindowId", "IconThemePath", "Menu", "ItemIsMenu",
    "IconName", "IconPixmap", "OverlayIconName", "OverlayIconPixmap", "AttentionIconName",
    "AttentionIconPixmap", "AttentionMovieName", "ToolTip", 0};
static const char *const menu_props[] = {"Version", "TextDirection", "Status", "IconThemePath", 0};

static int sni_prop(struct db_w *w, const char *n)
{
    if (rt_streq(n, "Category")) dw_var_s(w, "Communications");
    else if (rt_streq(n, "Id")) dw_var_s(w, "elo");
    else if (rt_streq(n, "Title")) dw_var_s(w, "Elo");
    else if (rt_streq(n, "Status")) dw_var_s(w, "Active");
    else if (rt_streq(n, "WindowId")) dw_var_i(w, 0);
    else if (rt_streq(n, "Menu")) dw_var_o(w, MENU_PATH);
    else if (rt_streq(n, "ItemIsMenu")) dw_var_b(w, 0);
    else if (rt_streq(n, "IconName")) dw_var_s(w, icon_name());
    else if (rt_streq(n, "IconThemePath") || rt_streq(n, "OverlayIconName") ||
             rt_streq(n, "AttentionIconName") || rt_streq(n, "AttentionMovieName"))
        dw_var_s(w, "");
    else if (rt_streq(n, "IconPixmap") || rt_streq(n, "OverlayIconPixmap") || rt_streq(n, "AttentionIconPixmap"))
        dw_sig(w, "a(iiay)"), dw_empty_pixmaps(w);
    else if (rt_streq(n, "ToolTip")) {
        dw_sig(w, "(sa(iiay)ss)");
        dw_pad(w, 8);
        dw_str(w, icon_name());
        dw_empty_pixmaps(w);
        dw_str(w, "Elo");
        dw_str(w, state_text());
    } else
        return 0;
    return 1;
}

static int menu_prop(struct db_w *w, const char *n)
{
    if (rt_streq(n, "Version")) dw_sig(w, "u"), dw_u32(w, 3);
    else if (rt_streq(n, "TextDirection")) dw_var_s(w, "ltr");
    else if (rt_streq(n, "Status")) dw_var_s(w, "normal");
    else if (rt_streq(n, "IconThemePath")) {
        dw_sig(w, "as");
        unsigned a = dw_abegin(w, 4);
        dw_aend(w, a, 4);
    } else
        return 0;
    return 1;
}

/* ---------------------------------------------------------- dispatcher */
static void reply(struct db_msg *m, const char *sig, const struct db_w *w)
{
    if (m->flags & DB_NO_REPLY) return;
    db_send(&sess, DB_RETURN, 0, m->sender, 0, 0, 0, m->serial, 0, sig, w);
}

static void reply_error(struct db_msg *m, const char *name, const char *text)
{
    struct db_w w;
    if (m->flags & DB_NO_REPLY) return;
    dw_init(&w, rep_buf, sizeof rep_buf);
    dw_str(&w, text);
    db_send(&sess, DB_ERROR, 0, m->sender, 0, 0, 0, m->serial, name, "s", &w);
}

static void handle_properties(struct db_msg *m, int sni, struct db_r *r, struct db_w *w)
{
    const char *want_iface = sni ? "org.kde.StatusNotifierItem" : "com.canonical.dbusmenu";
    int (*one)(struct db_w *, const char *) = sni ? sni_prop : menu_prop;
    const char *const *all = sni ? sni_props : menu_props;
    if (rt_streq(m->member, "Get") && rt_streq(m->sig, "ss")) {
        const char *iface = dr_str(r), *name = dr_str(r);
        if (*iface && !rt_streq(iface, want_iface)) {
            reply_error(m, "org.freedesktop.DBus.Error.UnknownInterface", "Unknown interface");
        } else if (one(w, name)) {
            reply(m, "v", w);
        } else {
            reply_error(m, "org.freedesktop.DBus.Error.UnknownProperty", "Unknown property");
        }
    } else if (rt_streq(m->member, "GetAll") && rt_streq(m->sig, "s")) {
        const char *iface = dr_str(r);
        unsigned a = dw_abegin(w, 8);
        if (!*iface || rt_streq(iface, want_iface))
            for (int i = 0; all[i]; i++) {
                dw_pad(w, 8);
                dw_str(w, all[i]);
                one(w, all[i]);
            }
        dw_aend(w, a, 8);
        reply(m, "a{sv}", w);
    } else if (rt_streq(m->member, "Set")) {
        reply_error(m, "org.freedesktop.DBus.Error.PropertyReadOnly", "Properties are read only");
    } else {
        reply_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
    }
}

static void handle_menu(struct db_msg *m, struct db_r *r, struct db_w *w)
{
    const char *mb = m->member, *sig = m->sig;
    if (rt_streq(mb, "GetLayout") && rt_streq(sig, "iias")) {
        int parent = (int)dr_u32(r), depth = (int)dr_u32(r);
        if (parent < 0 || parent > ID_LAST) {
            reply_error(m, "org.freedesktop.DBus.Error.InvalidArgs", "Unknown menu item");
            return;
        }
        dw_u32(w, menu_rev);
        put_item(w, parent, depth != 0);
        reply(m, "u(ia{sv}av)", w);
    } else if (rt_streq(mb, "GetGroupProperties") && rt_streq(sig, "aias")) {
        unsigned n = dr_u32(r), end = r->pos + n;
        unsigned a = dw_abegin(w, 8);
        if (!r->err && n <= r->len - r->pos) {
            if (!n)
                for (int i = 0; i <= ID_LAST; i++) dw_pad(w, 8), dw_u32(w, (unsigned)i), item_props(w, i, 0);
            while (!r->err && r->pos < end) {
                int id = (int)dr_u32(r);
                if (!r->err && id >= 0 && id <= ID_LAST) dw_pad(w, 8), dw_u32(w, (unsigned)id), item_props(w, id, 0);
            }
        }
        dw_aend(w, a, 8);
        reply(m, "a(ia{sv})", w);
    } else if (rt_streq(mb, "GetProperty") && rt_streq(sig, "is")) {
        int id = (int)dr_u32(r);
        const char *name = dr_str(r);
        if (!r->err && item_props(w, id, name)) reply(m, "v", w);
        else reply_error(m, "org.freedesktop.DBus.Error.InvalidArgs", "Unknown property");
    } else if (rt_streq(mb, "Event") && rt_streq(sig, "isvu")) {
        int id = (int)dr_u32(r);
        int clicked = rt_streq(dr_str(r), "clicked") && !r->err;
        reply(m, "", 0);
        if (clicked) on_click(id);
    } else if (rt_streq(mb, "EventGroup") && rt_streq(sig, "a(isvu)")) {
        int clicks[8], nc = 0;
        unsigned n = dr_u32(r);
        if (!r->err && !dr_pad(r, 8) && n <= r->len - r->pos) {
            unsigned end = r->pos + n;
            while (!r->err && r->pos < end) {
                dr_pad(r, 8);
                int id = (int)dr_u32(r);
                int clicked = rt_streq(dr_str(r), "clicked");
                dr_skip(r, "v", 0);
                dr_u32(r);
                if (!r->err && clicked && nc < 8) clicks[nc++] = id;
            }
        }
        unsigned a = dw_abegin(w, 4);
        dw_aend(w, a, 4);
        reply(m, "ai", w);
        for (int i = 0; i < nc; i++) on_click(clicks[i]);
    } else if (rt_streq(mb, "AboutToShow") && rt_streq(sig, "i")) {
        dw_u32(w, (unsigned)sync_auto());
        reply(m, "b", w);
    } else if (rt_streq(mb, "AboutToShowGroup") && rt_streq(sig, "ai")) {
        sync_auto();
        unsigned a = dw_abegin(w, 4);
        dw_aend(w, a, 4);
        a = dw_abegin(w, 4);
        dw_aend(w, a, 4);
        reply(m, "aiai", w);
    } else {
        reply_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
    }
}

static void handle_call(struct db_msg *m)
{
    struct db_w w;
    struct db_r r = {m->body, m->body_len, 0, 0};
    const char *ifc = m->iface ? m->iface : "", *mb = m->member;
    int sni = rt_streq(m->path, SNI_PATH), menu = rt_streq(m->path, MENU_PATH);
    dw_init(&w, rep_buf, sizeof rep_buf);
    if (rt_streq(ifc, APP_BUS) && rt_streq(mb, "Show") && rt_streq(m->path, "/")) {
        reply(m, "", 0);
        open_window(0);
    } else if (rt_streq(ifc, "org.freedesktop.DBus.Peer") || (!*ifc && (rt_streq(mb, "Ping") || rt_streq(mb, "GetMachineId")))) {
        if (rt_streq(mb, "Ping")) {
            reply(m, "", 0);
        } else if (rt_streq(mb, "GetMachineId")) {
            char id[64];
            int n = read_small("/etc/machine-id", id, sizeof id);
            while (n > 0 && (id[n - 1] == '\n' || id[n - 1] == ' ')) id[--n] = 0;
            dw_str(&w, n > 0 ? id : "");
            reply(m, "s", &w);
        } else {
            reply_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
        }
    } else if (rt_streq(mb, "Introspect") && (!*ifc || rt_streq(ifc, "org.freedesktop.DBus.Introspectable"))) {
        dw_str(&w, sni ? xml_sni : menu ? xml_menu : rt_streq(m->path, "/") ? xml_root
                                                    : XML_HEAD "</node>");
        reply(m, "s", &w);
    } else if (!sni && !menu) {
        reply_error(m, "org.freedesktop.DBus.Error.UnknownObject", "No such object");
    } else if (rt_streq(ifc, "org.freedesktop.DBus.Properties") ||
               (!*ifc && (rt_streq(mb, "Get") || rt_streq(mb, "GetAll") || rt_streq(mb, "Set")))) {
        handle_properties(m, sni, &r, &w);
    } else if (sni && (!*ifc || rt_streq(ifc, "org.kde.StatusNotifierItem"))) {
        if (rt_streq(mb, "ProvideXdgActivationToken") && rt_streq(m->sig, "s")) {
            struct rt_sb t;
            sb_init(&t, token, sizeof token);
            sb_add(&t, dr_str(&r));
            if (!t.ok) token[0] = 0;
            reply(m, "", 0);
        } else if (rt_streq(mb, "Activate") || rt_streq(mb, "SecondaryActivate")) {
            reply(m, "", 0);
            open_window(1);
        } else if (rt_streq(mb, "ContextMenu") || rt_streq(mb, "Scroll"))
            reply(m, "", 0);
        else
            reply_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
    } else if (menu && (!*ifc || rt_streq(ifc, "com.canonical.dbusmenu"))) {
        handle_menu(m, &r, &w);
    } else {
        reply_error(m, "org.freedesktop.DBus.Error.UnknownInterface", "Unknown interface");
    }
}

static void on_notice(struct db_msg *m)
{
    struct db_r r = {m->body, m->body_len, 0, 0};
    unsigned id = dr_u32(&r);
    const char *what = dr_str(&r);
    for (int i = 0; i < 4 && !r.err; i++) if (id && notes[i].id == id) {
        if (rt_streq(m->member, "ActivationToken")) { /* lets the window come to the front on Wayland */
            path_join(token, sizeof token, what, "");
        } else if (rt_streq(what, "default")) {
            char l[32];
            struct rt_sb s;
            sb_init(&s, l, sizeof l);
            sb_add(&s, "show "), sb_add(&s, notes[i].peer), sb_add(&s, "\n");
            svc_send(l);
            if (window_pid <= 0) open_window(1); /* an open one hears it from the service */
        }
    }
}
static void on_session_msg(struct db_conn *c, struct db_msg *m)
{
    (void)c;
    if (m->type == DB_CALL) {
        handle_call(m);
    } else if (m->type == DB_RETURN && rt_streq(m->sig, "u")) {
        struct db_r r = {m->body, m->body_len, 0, 0};
        unsigned id = dr_u32(&r);
        for (int i = 0; i < 4; i++) if (!r.err && notes[i].serial == m->reply_serial) notes[i].id = id;
    } else if (m->type == DB_SIGNAL && rt_streq(m->iface, "org.freedesktop.Notifications") && rt_streq(m->sig, "us")) {
        on_notice(m);
    } else if (m->type == DB_SIGNAL && rt_streq(m->member, "NameOwnerChanged") &&
               rt_streq(m->sender, "org.freedesktop.DBus") && rt_streq(m->sig, "sss")) {
        struct db_r r = {m->body, m->body_len, 0, 0};
        const char *name = dr_str(&r);
        dr_str(&r);
        const char *owner = dr_str(&r);
        if (!r.err && rt_streq(name, WATCHER) && *owner) register_sni();
    }
}

/* ---------------------------------------------------------------- main */
static void init_paths(void)
{
    const char *cfg = rt_getenv("XDG_CONFIG_HOME"), *home = rt_getenv("HOME");
    char base[400];
    if (cfg && *cfg == '/') path_join(base, sizeof base, cfg, "");
    else if (home && *home == '/') path_join(base, sizeof base, home, "/.config");
    else base[0] = 0;
    if (*base) path_join(p_cfg_auto, sizeof p_cfg_auto, base, "/autostart"), path_join(p_auto, sizeof p_auto, base, "/autostart/elo.desktop");
    rt_ssize n = rt_readlink("/proc/self/exe", self_exe, sizeof self_exe - 1);
    self_exe[n > 0 ? n : 0] = 0;
    if (n <= 0) path_join(self_exe, sizeof self_exe, "elo", "");
    static const char *const vars[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (int i = 0; i < 3; i++) {
        const char *v = rt_getenv(vars[i]);
        if (v && *v) {
            pt = rt_startswith(v, "pt");
            break;
        }
    }
}
static int single_instance(void)
{
    char path[400];
    const char *rd = rt_getenv("XDG_RUNTIME_DIR");
    if (!rd || *rd != '/') return 1;
    path_join(path, sizeof path, rd, "/elo.lock");
    int fd = rt_open(path, RT_O_WRONLY | RT_O_CREAT | RT_O_CLOEXEC, 0600);
    return fd >= 0 && rt_flock(fd, RT_LOCK_EX | RT_LOCK_NB) == 0;
}
static void bus(const char *member, const char *text)
{
    struct db_w w;
    int name = text && rt_streq(member, "RequestName");
    dw_init(&w, sig_buf, sizeof sig_buf);
    dw_str(&w, text);
    if (name) dw_u32(&w, 4); /* DBUS_NAME_FLAG_DO_NOT_QUEUE */
    db_call(&sess, 0, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", member, name ? "su" : "s", &w);
}

int main(int argc, char **argv)
{
    init_paths();
    if (rt_getenv("ELO_SOCK")) sock_file = rt_getenv("ELO_SOCK");       /* tests */
    if (rt_getenv("ELO_WINDOW")) window_path = rt_getenv("ELO_WINDOW");
    int only_tray = argc > 1 && rt_streq(argv[1], "--tray");
    if (argc > 1 && !only_tray) {
        static const char use[] = "usage: elo [--tray]\nOpens Elo; --tray starts only the icon. For the command line: elod status\n";
        if (rt_streq(argv[1], "--version")) rt_write_all(1, "elo " ELO_VERSION "\n", sizeof("elo " ELO_VERSION "\n") - 1);
        else rt_write_all(1, use, sizeof use - 1);
        return 0;
    }
    int first = single_instance();
    unsigned long mask = 1UL << (RT_SIGHUP - 1) | 1UL << (RT_SIGINT - 1) | 1UL << (RT_SIGTERM - 1) |
                         1UL << (RT_SIGCHLD - 1) | 1UL << (RT_SIGPIPE - 1);
    rt_sigmask(RT_SIG_BLOCK, &mask);
    int sfd = rt_signalfd(&mask);
    const char *addr = rt_getenv("DBUS_SESSION_BUS_ADDRESS");
    char fallback[420];
    if (!addr) {
        const char *rd = rt_getenv("XDG_RUNTIME_DIR");
        struct rt_sb a;
        sb_init(&a, fallback, sizeof fallback);
        sb_add(&a, "unix:path="), sb_add(&a, rd ? rd : ""), sb_add(&a, "/bus");
        addr = fallback;
    }
    if (sfd < 0 || db_open(&sess, addr) < 0) {
        rt_log("cannot connect to the session bus", 0);
        return 1;
    }
    if (!first) {
        if (only_tray) return 0;
        return db_call(&sess, DB_NO_REPLY, APP_BUS, "/", APP_BUS, "Show", "", 0) ? 0 : 1;
    }
    struct rt_sb s;
    sb_init(&s, sni_name, sizeof sni_name);
    sb_add(&s, "org.kde.StatusNotifierItem-"), sb_num(&s, (unsigned long)rt_getpid()), sb_add(&s, "-1");
    bus("RequestName", APP_BUS);
    bus("RequestName", sni_name);
    bus("AddMatch", "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                    "member='NameOwnerChanged',path='/org/freedesktop/DBus',arg0='" WATCHER "'");
    bus("AddMatch", "type='signal',sender='org.freedesktop.Notifications',interface='org.freedesktop.Notifications',member='ActionInvoked'");
    bus("AddMatch", "type='signal',sender='org.freedesktop.Notifications',interface='org.freedesktop.Notifications',member='ActivationToken'");
    autostart_on = autostart_enabled();
    svc_open();
    register_sni();
    if (!only_tray) open_window(0);
    for (;;) {
        long t = rt_clock_ms(RT_CLOCK_MONOTONIC);
        if (quit_wanted && (svc < 0 || t >= quit_at)) return 0;
        if (svc < 0 && t >= svc_next) {
            svc_open();
            svc_next = t + 5000;
            if (svc >= 0) refresh_ui();
        }
        struct rt_pollfd f[3] = {{sess.fd, RT_POLLIN, 0}, {sfd, RT_POLLIN, 0}, {svc, RT_POLLIN, 0}};
        struct rt_timespec w = {1, 0};
        int r = rt_poll(f, svc >= 0 ? 3 : 2, quit_wanted || svc < 0 ? &w : 0);
        if (r < 0 && r != -RT_EINTR) return 1;
        if (r <= 0) continue;
        if (f[0].revents && db_read(&sess, on_session_msg) < 0) return 0; /* the session ended */
        if (f[1].revents) {
            struct rt_sigfd_info si;
            while (rt_read(sfd, &si, sizeof si) == (rt_ssize)sizeof si) {
                if (si.signo == RT_SIGCHLD) reap();
                else if (si.signo != RT_SIGPIPE) {
                    hush();
                    if (window_pid > 0) rt_kill(window_pid, RT_SIGTERM);
                    return 0;
                }
            }
        }
        if (svc >= 0 && f[2].revents) svc_read();
    }
}
