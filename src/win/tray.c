/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* elo.exe: the icon next to the clock of Windows.
 *
 * The same as src/elo.c on Linux: a click opens the window, the menu
 * connects, disconnects and quits. It hears about friends from the service,
 * which it starts, and sleeps the rest of the time. Quit closes everything:
 * the service stops too, and the network goes away. */
#include "../elo.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "link.h"
#include "names.h"

enum { ID_STATE = 100, ID_STOP, ID_OPEN, ID_ON, ID_AUTO, ID_QUIT };
#define WM_ICON (WM_APP + 1)
#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define APPROVED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"

static HWND me;
static HANDLE svc = INVALID_HANDLE_VALUE, window, ring, looking, show_event, quit_event, one;
static OVERLAPPED in, out;
static char buf[1024], text[4096], note_peer[9]; /* whose message is in the notice */
static int text_len, net_on, n_up, n_all, busy /* 1 in a call, 2 the screen is shown, 4 a friend uses this PC, 8 a newer version is out */, pt, quitting, light, tries, met, gone;
static ULONGLONG next_try, quit_at;
static UINT taskbar_again;
static wchar_t dir[MAX_PATH], exe[MAX_PATH];
static NOTIFYICONDATAW icon = {.cbSize = sizeof icon};
#define T(en, por) (pt ? (por) : (en))

/* ------------------------------------------------------- start with Windows */
static int autostart(void)
{
    wchar_t v[MAX_PATH * 2];
    BYTE a[12] = {0};
    DWORD n = sizeof v, k = sizeof a;
    if (RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"Elo", RRF_RT_REG_SZ, 0, v, &n)) return 0;
    /* turned off in the Task Manager: the first byte is odd */
    return RegGetValueW(HKEY_CURRENT_USER, APPROVED_KEY, L"Elo", RRF_RT_REG_BINARY, 0, a, &k) || !(a[0] & 1);
}
static void set_autostart(int on)
{
    wchar_t v[MAX_PATH + 20];
    if (!on) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Elo");
        return;
    }
    int n = _snwprintf(v, MAX_PATH + 19, L"\"%ls\" --tray", exe);
    v[MAX_PATH + 19] = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"Elo", REG_SZ, v, (DWORD)(n + 1) * sizeof *v);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, APPROVED_KEY, L"Elo");
}

/* --------------------------------------------------------------- the icon */
static const wchar_t *state_text(void)
{
    static wchar_t b[120];
    int n = 0;
    if (svc == INVALID_HANDLE_VALUE) return tries < 20 ? T(L"Starting…", L"Iniciando…") : T(L"Service not running", L"Serviço parado");
    if (busy & 8) return T(L"Update Elo to go on", L"Atualize o Elo para continuar");
    if (!net_on) return T(L"Disconnected", L"Desconectado");
    if (!n_all) return T(L"Connected, no friends yet", L"Conectado, nenhum amigo ainda");
    if (busy & 4) n += _snwprintf(b + n, 119 - n, L"%ls · ", T(L"A friend is using this PC", L"Um amigo está usando este PC"));
    if (busy & 2) n += _snwprintf(b + n, 119 - n, L"%ls · ", T(L"Sharing your screen", L"Compartilhando sua tela"));
    if (busy & 1) n += _snwprintf(b + n, 119 - n, L"%ls · ", T(L"In a call", L"Em chamada"));
    _snwprintf(b + n, 119 - n, n_all == 1 ? T(L"%d of %d friend online", L"%d de %d amigo online") : T(L"%d of %d friends online", L"%d de %d amigos online"), n_up, n_all);
    return b;
}
static void draw(DWORD how)
{
    int st = svc == INVALID_HANDLE_VALUE || !net_on ? 0 : 1 + ((busy & 3) | (busy & 4) >> 1) /* who uses the PC also sees it */, size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(me));
    HICON old = icon.hIcon;
    icon.hWnd = me, icon.uID = 1, icon.uCallbackMessage = WM_ICON, icon.uVersion = NOTIFYICON_VERSION_4;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    icon.hIcon = LoadImageW(GetModuleHandleW(0), MAKEINTRESOURCEW((light ? 21 : 11) + st), IMAGE_ICON, size, size, 0);
    _snwprintf(icon.szTip, 127, L"Elo\n%ls", state_text());
    if (Shell_NotifyIconW(how, &icon) && how == NIM_ADD) Shell_NotifyIconW(NIM_SETVERSION, &icon);
    else if (how == NIM_MODIFY && !Shell_NotifyIconW(NIM_MODIFY, &icon) && Shell_NotifyIconW(NIM_ADD, &icon)) Shell_NotifyIconW(NIM_SETVERSION, &icon);
    if (old) DestroyIcon(old);
}
static void look(void)
{
    DWORD v = 0, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, 0, &v, &n);
    light = v != 0;
}
static void notify(const char *who, const wchar_t *what, const char *peer, int own) /* a click opens the chat with peer; own: Elo plays its own sound */
{
    NOTIFYICONDATAW n = icon;
    lstrcpynA(note_peer, peer, sizeof note_peer);
    n.uFlags = NIF_INFO, n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON | NIIF_RESPECT_QUIET_TIME | (own ? NIIF_NOSOUND : 0);
    n.hBalloonIcon = LoadImageW(GetModuleHandleW(0), L"IDI_ICON1", IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED);
    *n.szInfoTitle = 0;
    MultiByteToWideChar(CP_UTF8, 0, who, -1, n.szInfoTitle, 63), n.szInfoTitle[63] = 0;
    lstrcpynW(n.szInfo, what, 255);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

/* The window program, unseen. "--play SOUND": it knows the settings that turn
 * the sounds off. "--look": it asks the sites which version is the newest one. */
static HANDLE unseen(const wchar_t *how, const wchar_t *what)
{
    wchar_t p[MAX_PATH + 20], c[MAX_PATH + 60];
    STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_FORCEOFFFEEDBACK};
    PROCESS_INFORMATION pi;
    _snwprintf(p, MAX_PATH + 19, L"%lselo-window.exe", dir), p[MAX_PATH + 19] = 0;
    _snwprintf(c, MAX_PATH + 59, L"\"%ls\" %ls %ls", p, how, what), c[MAX_PATH + 59] = 0;
    if (!CreateProcessW(p, c, 0, 0, FALSE, 0, 0, dir, &si, &pi)) return 0;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static HANDLE play(const wchar_t *what) { return unseen(L"--play", what); }
static void hush(void)
{
    if (ring) TerminateProcess(ring, 0), CloseHandle(ring), ring = 0;
}
static void look_end(void)
{
    if (looking) TerminateProcess(looking, 0), CloseHandle(looking), looking = 0;
}

/* ------------------------------------------------------------ the service */
static void hear(void)
{
    HANDLE e = in.hEvent;
    memset(&in, 0, sizeof in), in.hEvent = e, ResetEvent(e);
    gone = !ReadFile(svc, buf, sizeof buf, 0, &in) && GetLastError() != ERROR_IO_PENDING;
    if (gone) SetEvent(e); /* closed: heard() is next, and nothing is on its way that it could ask about */
}
static void tell(const char *line)
{
    DWORD n;
    if (svc == INVALID_HANDLE_VALUE) return;
    ResetEvent(out.hEvent), out.Offset = out.OffsetHigh = 0;
    if (!WriteFile(svc, line, (DWORD)strlen(line), 0, &out)) {
        if (GetLastError() != ERROR_IO_PENDING) return;
        if (WaitForSingleObject(out.hEvent, 1000)) CancelIoEx(svc, &out);
    }
    GetOverlappedResult(svc, &out, &n, TRUE);
}
/* "PEER, name and text with tabs between them": a click on it opens that chat */
static void notify_chat(char *l, char kind)
{
    wchar_t w[1024];
    char *p[3] = {l, 0, 0};
    int n = 1;
    for (char *c = l; *c && n < 3; c++) if (*c == '\t') *c = 0, p[n++] = c + 1;
    if (n < 3 || strlen(l) != 8) return;
    lstrcpyW(w, kind == 'f' ? T(L"Wants to send you a file: ", L"Quer mandar um arquivo: ") : L"");
    int at = lstrlenW(w);
    if (kind == 's') lstrcpyW(w, T(L"Wants to show you their screen. Click to watch.", L"Quer mostrar a tela para você. Clique para assistir."));
    else if (kind == 'r') lstrcpyW(w, T(L"Wants to use this PC. Click to answer.", L"Quer usar este PC. Clique para responder."));
    else if (kind == 'v') lstrcpyW(w, T(L"Is using this PC now, as you allowed.", L"Está usando este PC agora, como você permitiu."));
    else if (kind == 'o') lstrcpyW(w, *p[2] == '1' ? T(L"Is out of this PC, and has to ask the next time.", L"Saiu deste PC e, da próxima vez, precisa pedir.") : T(L"Is out of this PC.", L"Saiu deste PC."));
    else if (!MultiByteToWideChar(CP_UTF8, 0, p[2], -1, w + at, 1024 - at)) return;
    notify(p[1], w, l, 1);
    HANDLE h = play(L"message");
    if (h) CloseHandle(h);
}
/* the parts of a line with tabs between them; returns how many there are */
static int parts(char *b, char **p, int most)
{
    int n = 1;
    p[0] = b;
    for (char *c = b; *c && n < most; c++) if (*c == '\t') *c = 0, p[n++] = c + 1;
    return n;
}
static void sound(const wchar_t *what)
{
    HANDLE h = play(what);
    if (h) CloseHandle(h);
}
/* "SHOW N PEER, names, network": friends that came online */
static void friends_online(char *l)
{
    int show = 0, n = 0, at = 0;
    char *p[3], t[200];
    wchar_t x[300] = L"";
    if (sscanf(l, "%d %d %n", &show, &n, &at) < 2 || !at || n < 1 || parts(l + at, p, 3) != 3 || strlen(p[0]) != 8) return;
    if (show && n > 1) {
        snprintf(t, sizeof t, pt ? "%d amigos online" : "%d friends online", n);
        MultiByteToWideChar(CP_UTF8, 0, p[1], -1, x, 299), notify(t, x, "", 1);
    } else if (show) {
        snprintf(t, sizeof t, pt ? "%s está online" : "%s is online", p[1]);
        lstrcpyW(x, *p[2] ? T(L"Just connected to ", L"Conectou agora na rede ") : T(L"Connected directly to you", L"Conectado direto com você"));
        int k = lstrlenW(x);
        MultiByteToWideChar(CP_UTF8, 0, p[2], -1, x + k, 299 - k), notify(t, x, p[0], 1);
    }
    sound(L"online"); /* the window program knows whether the person wants to hear it */
}
/* "SHOW NETWORK, name, name of the network, how many": somebody came into the call */
static void friend_joined(char *l)
{
    int show = 0, at = 0;
    char *p[4], t[200];
    wchar_t x[300] = L"";
    if (sscanf(l, "%d %n", &show, &at) < 1 || !at || parts(l + at, p, 4) != 4 || strlen(p[0]) != 8) return;
    if (show) {
        snprintf(t, sizeof t, pt ? "%s entrou na chamada" : "%s joined the call", p[1]);
        MultiByteToWideChar(CP_UTF8, 0, p[2], -1, x, 200);
        int k = lstrlenW(x);
        _snwprintf(x + k, 299 - k, T(L"  ·  %d in the call", L"  ·  %d na chamada"), atoi(p[3]));
        notify(t, x, p[0], 1);
    }
    sound(L"joined");
}
static void start_window(const wchar_t *how);
/* A newer version is out, and this one is over. While the network is still open
 * a notice is enough. When it is closed the window comes by itself, once: only
 * the update is left to do here. */
static void over(int told)
{
    static int shown;
    if (!(busy & 8)) shown = 0;
    else if (net_on && !told) notify("Elo", T(L"A new version is out, and this one stops connecting in a few minutes. Click to update.", L"Saiu uma versão nova, e esta para de se conectar em alguns minutos. Clique para atualizar."), "", 0);
    else if (!net_on && !shown) shown = 1, start_window(0);
}
static void line(char *l)
{
    if (!strncmp(l, "state ", 6)) {
        int told = busy & 8;
        busy = 0, sscanf(l + 6, "%d %d %d %d", &net_on, &n_up, &n_all, &busy), draw(NIM_MODIFY), over(told);
    } else if (!strcmp(l, "look")) {
        look_end(), looking = unseen(L"--look", L"");
    } else if (!strcmp(l, "files")) {
        start_window(L"--files");
    } else if (!strncmp(l, "online ", 7)) {
        friends_online(l + 7);
    } else if (!strncmp(l, "joined ", 7)) {
        friend_joined(l + 7);
    } else if (!strncmp(l, "ask ", 4)) {
        notify(l + 4, T(L"Wants to join your network. Open Elo to accept.", L"Quer entrar na sua rede. Abra o Elo para aceitar."), "", 0);
    } else if (!strncmp(l, "ring ", 5) && strlen(l) >= 14 && l[13] == '\t') {
        l[13] = 0;
        notify(l + 14, T(L"Incoming voice call. Click to answer or decline.", L"Chamada de voz. Clique para atender ou recusar."), l + 5, 1);
        hush(), ring = play(L"ringing");
    } else if (!strcmp(l, "hush")) {
        hush();
    } else if (!strncmp(l, "msg ", 4)) {
        notify_chat(l + 4, 'm');
    } else if (!strncmp(l, "file ", 5)) {
        notify_chat(l + 5, 'f');
    } else if (!strncmp(l, "screen ", 7)) {
        notify_chat(l + 7, 's');
    } else if (!strncmp(l, "remote ", 7)) {
        notify_chat(l + 7, 'r');
    } else if (!strncmp(l, "out ", 4)) {
        notify_chat(l + 4, 'o');
    } else if (!strncmp(l, "serve ", 6)) {
        notify_chat(l + 6, 'v'), start_window(L"--serve"); /* no question for the person: a window that nobody sees lets the friend in */
    }
}
static void heard(void)
{
    DWORD n = 0;
    if (gone || !GetOverlappedResult(svc, &in, &n, FALSE) || !n) {
        if (!gone && GetLastError() == ERROR_IO_INCOMPLETE) return;
        CloseHandle(svc), svc = INVALID_HANDLE_VALUE, ResetEvent(in.hEvent), hush();
        gone = net_on = n_up = busy = text_len = 0, tries = 0, next_try = GetTickCount64() + 1000;
        draw(NIM_MODIFY);
        return;
    }
    if (text_len + (int)n >= (int)sizeof text) text_len = 0;
    memcpy(text + text_len, buf, n), text_len += (int)n;
    for (char *e; (e = memchr(text, '\n', (size_t)text_len));) *e = 0, line(text), text_len -= (int)(e + 1 - text), memmove(text, e + 1, (size_t)text_len);
    hear();
}
static void quit(void);
static void dial(void)
{
    svc = elo_link(ELO_PIPE);
    if (svc != INVALID_HANDLE_VALUE) {
        tries = 0, met = 1, hear(), tell("tray\n");
        return;
    }
    DWORD e = GetLastError() == ERROR_FILE_NOT_FOUND && tries % 20 == 0 ? elo_start() : 0;
    if (met && (e == ERROR_SERVICE_DOES_NOT_EXIST || e == ERROR_SERVICE_MARKED_FOR_DELETE || e == ERROR_SERVICE_DISABLED)) { /* Elo was removed, maybe by another person */
        quit();
        return;
    }
    next_try = GetTickCount64() + (++tries < 40 ? 150 : 5000);
    if (tries == 20) draw(NIM_MODIFY);
}

/* ------------------------------------------------------------- the window */
static void start_window(const wchar_t *how) /* "--serve" and "--files" stay out of sight */
{
    wchar_t p[MAX_PATH + 20], c[MAX_PATH + 60];
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    if (window) { /* already open: it shows itself again */
        if (!how) AllowSetForegroundWindow(GetProcessId(window)), SetEvent(show_event);
        return;
    }
    _snwprintf(p, MAX_PATH + 19, L"%lselo-window.exe", dir), p[MAX_PATH + 19] = 0;
    _snwprintf(c, MAX_PATH + 59, L"\"%ls\" %ls", p, how ? how : L""), c[MAX_PATH + 59] = 0;
    ResetEvent(show_event), ResetEvent(quit_event);
    if (!CreateProcessW(p, c, 0, 0, FALSE, 0, 0, dir, &si, &pi)) return;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread), window = pi.hProcess;
}
static void open_window(void) { start_window(0); }
static void open_notice(void)
{
    char l[32];
    if (!*note_peer) {
        open_window();
        return;
    }
    snprintf(l, sizeof l, "show %s\n", note_peer), tell(l), *note_peer = 0;
    if (window) AllowSetForegroundWindow(GetProcessId(window)); /* it hears it from the service */
    else open_window();
}
static void window_closed(void)
{
    DWORD code = 0;
    GetExitCodeProcess(window, &code), CloseHandle(window), window = 0;
    if (code != 10) return;
    /* a new version was installed: go on as the new program */
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    Shell_NotifyIconW(NIM_DELETE, &icon), DestroyWindow(me), CloseHandle(one); /* nothing left that the new one could take for a running Elo */
    if (CreateProcessW(exe, 0, 0, 0, FALSE, 0, 0, dir, &si, &pi)) AllowSetForegroundWindow(pi.dwProcessId);
    ExitProcess(0);
}
static void quit(void)
{
    hush(), look_end(); /* its answer would call the service again */
    if (window) SetEvent(quit_event);
    tell("quit\n");
    quitting = 1, quit_at = GetTickCount64() + 3000;
}
static void menu(int x, int y)
{
    HMENU m = CreatePopupMenu();
    int on = svc != INVALID_HANDLE_VALUE;
    AppendMenuW(m, MF_STRING | MF_GRAYED, ID_STATE, state_text());
    if (busy & 4) AppendMenuW(m, MF_STRING, ID_STOP, T(L"End the Remote Access\tCtrl+F3", L"Encerrar o acesso remoto\tCtrl+F3"));
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, ID_OPEN, T(L"Open Elo", L"Abrir o Elo"));
    AppendMenuW(m, MF_STRING | (on ? 0 : MF_GRAYED), ID_ON, net_on ? T(L"Disconnect", L"Desconectar") : T(L"Connect", L"Conectar"));
    AppendMenuW(m, MF_STRING | (autostart() ? MF_CHECKED : 0), ID_AUTO, T(L"Start With Windows", L"Iniciar com o Windows"));
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, ID_QUIT, T(L"Quit", L"Sair"));
    SetMenuDefaultItem(m, ID_OPEN, FALSE);
    SetForegroundWindow(me); /* else a click elsewhere does not close it */
    TrackPopupMenuEx(m, TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : 0), x, y, me, 0);
    PostMessageW(me, WM_NULL, 0, 0), DestroyMenu(m);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    switch (m) {
    case WM_ICON:
        if (LOWORD(b) == NIN_SELECT || LOWORD(b) == NIN_KEYSELECT) open_window();
        if (LOWORD(b) == NIN_BALLOONUSERCLICK) open_notice();
        if (LOWORD(b) == WM_CONTEXTMENU) menu((short)LOWORD(a), (short)HIWORD(a));
        return 0;
    case WM_COMMAND:
        if (LOWORD(a) == ID_STOP) tell("let_go\n");
        if (LOWORD(a) == ID_OPEN) open_window();
        if (LOWORD(a) == ID_ON && busy & 8 && !net_on) open_window(); /* first the update */
        else if (LOWORD(a) == ID_ON) tell(net_on ? "off\n" : "on\n");
        if (LOWORD(a) == ID_AUTO) set_autostart(!autostart());
        if (LOWORD(a) == ID_QUIT) quit();
        return 0;
    case WM_SHOW_ELO: open_window(); return 0;
    case WM_QUIT_ELO: case WM_CLOSE: quit(); return 0; /* the installer */
    case WM_ENDSESSION:
        if (a) Shell_NotifyIconW(NIM_DELETE, &icon), ExitProcess(0);
        return 0;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_DPICHANGED: look(), draw(NIM_MODIFY); return 0;
    }
    if (m && m == taskbar_again) draw(NIM_ADD); /* Explorer started again */
    return DefWindowProcW(w, m, a, b);
}
/* dark menus where Windows is dark: every program that has them asks in this
 * way, which Microsoft never wrote down */
static void dark_menus(void)
{
    OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
    LONG (WINAPI *ver)(OSVERSIONINFOW *) = 0;
    int (WINAPI *mode)(int) = 0;
    FARPROC p = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    memcpy(&ver, &p, sizeof p);
    if (!ver || !ux || ver(&v) || v.dwBuildNumber < 18362) return;
    p = GetProcAddress(ux, MAKEINTRESOURCEA(135)), memcpy(&mode, &p, sizeof p);
    if (mode) mode(1); /* as the system says */
}

int WINAPI wWinMain(HINSTANCE h, HINSTANCE prev, wchar_t *args, int how)
{
    (void)prev, (void)how;
    int only_tray = wcsstr(args, L"--tray") != 0;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    GetModuleFileNameW(0, exe, MAX_PATH), lstrcpyW(dir, exe);
    wchar_t *bar = wcsrchr(dir, '\\');
    if (bar) bar[1] = 0;
    SetCurrentProcessExplicitAppUserModelID(ELO_APP_ID);
    wchar_t lang[40] = L""; /* as the window decides it */
    pt = GetEnvironmentVariableW(L"LANG", lang, 40) ? !wcsncmp(lang, L"pt", 2) : PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_PORTUGUESE;
    one = CreateMutexW(0, TRUE, ELO_MUTEX);
    for (int i = 0; GetLastError() == ERROR_ALREADY_EXISTS; i++) { /* only one per person; after an update the old one is about to end */
        HWND other = FindWindowW(ELO_TRAY_CLASS, 0);
        DWORD pid = 0;
        if (other) {
            GetWindowThreadProcessId(other, &pid), AllowSetForegroundWindow(pid);
            if (!only_tray) PostMessageW(other, WM_SHOW_ELO, 0, 0);
            return 0;
        }
        if (i == 30) return 0;
        CloseHandle(one), Sleep(100), one = CreateMutexW(0, TRUE, ELO_MUTEX);
    }
    show_event = CreateEventW(0, FALSE, FALSE, ELO_SHOW_EVENT), quit_event = CreateEventW(0, FALSE, FALSE, ELO_QUIT_EVENT);
    in.hEvent = CreateEventW(0, TRUE, FALSE, 0), out.hEvent = CreateEventW(0, TRUE, FALSE, 0);
    dark_menus(), look();
    WNDCLASSW c = {.lpfnWndProc = proc, .hInstance = h, .lpszClassName = ELO_TRAY_CLASS};
    RegisterClassW(&c);
    taskbar_again = RegisterWindowMessageW(L"TaskbarCreated");
    me = CreateWindowExW(0, ELO_TRAY_CLASS, L"Elo", WS_OVERLAPPED, 0, 0, 0, 0, 0, 0, h, 0);
    if (!me) return 1;
    /* the installer runs as administrator and this may not: let its word through */
    ChangeWindowMessageFilterEx(me, WM_QUIT_ELO, MSGFLT_ALLOW, 0), ChangeWindowMessageFilterEx(me, taskbar_again, MSGFLT_ALLOW, 0);
    dial(), draw(NIM_ADD);
    if (!only_tray) open_window();
    for (;;) {
        ULONGLONG t = GetTickCount64();
        if (quitting && ((svc == INVALID_HANDLE_VALUE && !window) || t >= quit_at)) break;
        if (svc == INVALID_HANDLE_VALUE && !quitting && t >= next_try) dial(), t = GetTickCount64();
        HANDLE w[2];
        DWORD n = 0, wait = quitting ? 100 : svc == INVALID_HANDLE_VALUE ? (DWORD)(next_try > t ? next_try - t : 0) : INFINITE;
        int s = -1, v = -1;
        if (svc != INVALID_HANDLE_VALUE) s = (int)n, w[n++] = in.hEvent;
        if (window) v = (int)n, w[n++] = window;
        DWORD r = MsgWaitForMultipleObjectsEx(n, w, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (s >= 0 && r == WAIT_OBJECT_0 + (DWORD)s) heard();
        else if (v >= 0 && r == WAIT_OBJECT_0 + (DWORD)v) window_closed();
        MSG m;
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) TranslateMessage(&m), DispatchMessageW(&m);
    }
    Shell_NotifyIconW(NIM_DELETE, &icon);
    return 0;
}
