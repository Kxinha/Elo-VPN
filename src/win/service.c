/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* service.c: Elo as a service of Windows.
 *
 *   elod service        what Windows starts, as SYSTEM: a network card needs that
 *   elod install        registers the service (the installer calls it)
 *   elod uninstall      "elod uninstall purge" also forgets what the windows remember
 *   elod update DIR     checks a downloaded version and installs it
 *   elod helper ...     the child process that talks with the router
 *   elod hands          the one for a friend who uses this PC as administrator, see admin.c
 *   elod COMMAND        the same commands as on Linux
 *
 * It runs only while the icon or the window is open. They talk with it
 * through a named pipe that is closed to other computers and to programs
 * without a person at the screen. */
#include "port.h"
#include "../elo.h"
#include "../update_key.h"
#include "../../vendor/monocypher-ed25519.h"
#include "../../vendor/monocypher.h"
#include "admin.h"
#include "link.h"
#include "names.h"
#include <aclapi.h>
#include <bcrypt.h>
#include <netfw.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <propsys.h>
#undef send
#undef recv

#define PIPES 8
#define OUT_MAX (1 << 20)

/* ------------------------------------------------------------- places */
static wchar_t dir_w[MAX_PATH * 2]; /* where this program is, with the last bar */
static char *dir_u;
static int as_service;
const char *win_dir(void) { return dir_u; }
static void find_dir(void)
{
    DWORD n = GetModuleFileNameW(0, dir_w, MAX_PATH * 2 - 1);
    while (n && dir_w[n - 1] != '\\') n--;
    dir_w[n] = 0, dir_u = utf8(dir_w);
}
static void path(wchar_t *o, size_t cap, const wchar_t *rest) { _snwprintf(o, cap - 1, L"%ls%ls", dir_w, rest), o[cap - 1] = 0; }

/* the last things that happened, for when something does not work */
void win_log(const char *b, int n)
{
    static SRWLOCK l = SRWLOCK_INIT;
    if (n <= 0) return;
    if (!as_service) { fwrite(b, 1, (size_t)n, stderr); return; }
    AcquireSRWLockExclusive(&l);
    wchar_t p[MAX_PATH * 2], old[MAX_PATH * 2];
    path(p, MAX_PATH * 2, L"Data\\log.txt"), path(old, MAX_PATH * 2, L"Data\\log.old.txt");
    HANDLE f = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_ALWAYS, 0, 0);
    LARGE_INTEGER size;
    if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size) && size.QuadPart > 200000) {
        CloseHandle(f), MoveFileExW(p, old, MOVEFILE_REPLACE_EXISTING);
        f = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_ALWAYS, 0, 0);
    }
    if (f != INVALID_HANDLE_VALUE) {
        SYSTEMTIME t;
        char h[40];
        DWORD k;
        GetLocalTime(&t);
        int hn = snprintf(h, sizeof h, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        WriteFile(f, h, (DWORD)hn, &k, 0), WriteFile(f, b, (DWORD)(n - 1), &k, 0), WriteFile(f, "\r\n", 2, &k, 0);
        CloseHandle(f);
    }
    ReleaseSRWLockExclusive(&l);
}
void win_note(const char *what, DWORD e)
{
    char b[300];
    int n = snprintf(b, sizeof b, "%s: %s\n", what, sys_error(-(int)(SYS_ERROR + e)));
    win_log(b, n < (int)sizeof b ? n : (int)sizeof b - 1);
}

/* ------------------------------------------ the programs of the person */
enum { FREE, NEW, OPEN, CLOSING };
struct client_pipe {
    HANDLE h;
    OVERLAPPED in, out;
    int state, reading, writing, eof, ilen, iat;
    char ib[4096];
    char *ob;          /* waiting to be sent, and what is being sent */
    size_t olen;
    char *wb;
};
static struct client_pipe pipes[PIPES];
static SRWLOCK plock = SRWLOCK_INIT;
static HANDLE kick, pipe_thread, stop_pipes;
static wchar_t *pipe_name;

static HANDLE instance(int first)
{
    /* SYSTEM and administrators everything; who is at the screen can talk;
     * other computers are refused whoever they say they are (REJECT_REMOTE) */
    static const wchar_t who[] = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x12019b;;;IU)";
    SECURITY_ATTRIBUTES a = {.nLength = sizeof a};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(who, SDDL_REVISION_1, &a.lpSecurityDescriptor, 0)) return INVALID_HANDLE_VALUE;
    HANDLE h = CreateNamedPipeW(pipe_name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPES + 1, 65536, 4096, 0, &a);
    DWORD e = GetLastError();
    LocalFree(a.lpSecurityDescriptor), SetLastError(e);
    return h;
}
/* the lock is held; returns 1 when there is something new for the main thread */
static int serve(struct client_pipe *p)
{
    DWORD n = 0;
    int news = 0;
    if (p->reading && (GetOverlappedResult(p->h, &p->in, &n, FALSE) || GetLastError() != ERROR_IO_INCOMPLETE)) {
        p->reading = 0, p->ilen = (int)n, p->iat = 0, news = 1;
        if (!n) p->eof = 1;
    }
    if (p->writing && (GetOverlappedResult(p->h, &p->out, &n, FALSE) || GetLastError() != ERROR_IO_INCOMPLETE))
        p->writing = 0, free(p->wb), p->wb = 0;
    if (p->state == OPEN && !p->reading && !p->eof && p->iat == p->ilen) {
        HANDLE ev = p->in.hEvent;
        memset(&p->in, 0, sizeof p->in), p->in.hEvent = ev, ResetEvent(ev);
        p->ilen = p->iat = 0;
        if (ReadFile(p->h, p->ib, sizeof p->ib, 0, &p->in) || GetLastError() == ERROR_IO_PENDING) p->reading = 1;
        else p->eof = 1, news = 1;
    }
    if (!p->writing && p->olen && p->state != FREE) {
        HANDLE ev = p->out.hEvent;
        DWORD k = (DWORD)p->olen;
        memset(&p->out, 0, sizeof p->out), p->out.hEvent = ev, ResetEvent(ev);
        p->wb = p->ob, p->ob = 0, p->olen = 0;
        if (WriteFile(p->h, p->wb, k, 0, &p->out) || GetLastError() == ERROR_IO_PENDING) p->writing = 1;
        else free(p->wb), p->wb = 0;
    }
    if (p->state == CLOSING) {
        if (p->reading || p->writing) CancelIoEx(p->h, 0), GetOverlappedResult(p->h, p->reading ? &p->in : &p->out, &n, TRUE);
        if (p->reading && p->writing) GetOverlappedResult(p->h, &p->out, &n, TRUE);
        CloseHandle(p->h), free(p->ob), free(p->wb);
        HANDLE a = p->in.hEvent, b = p->out.hEvent;
        memset(p, 0, sizeof *p), p->in.hEvent = a, p->out.hEvent = b;
        ResetEvent(a), ResetEvent(b);
    }
    return news;
}
static DWORD WINAPI pipes_loop(void *first)
{
    HANDLE door = first, ev[4 + 2 * PIPES];
    OVERLAPPED o = {.hEvent = CreateEventW(0, TRUE, FALSE, 0)};
    int waiting = 0;
    for (;;) {
        if (!waiting && door != INVALID_HANDLE_VALUE) {
            ResetEvent(o.hEvent);
            if (ConnectNamedPipe(door, &o) || GetLastError() == ERROR_PIPE_CONNECTED) SetEvent(o.hEvent);
            else if (GetLastError() != ERROR_IO_PENDING) CloseHandle(door), door = INVALID_HANDLE_VALUE;
            waiting = door != INVALID_HANDLE_VALUE;
        }
        int n = 0;
        ev[n++] = stop_pipes, ev[n++] = kick, ev[n++] = o.hEvent;
        for (int i = 0; i < PIPES; i++) ev[n++] = pipes[i].in.hEvent, ev[n++] = pipes[i].out.hEvent;
        DWORD r = WaitForMultipleObjects((DWORD)n, ev, FALSE, door == INVALID_HANDLE_VALUE ? 1000 : INFINITE);
        if (r == WAIT_OBJECT_0) break;
        if (waiting && WaitForSingleObject(o.hEvent, 0) == WAIT_OBJECT_0) {
            int at = -1;
            waiting = 0;
            AcquireSRWLockExclusive(&plock);
            for (int i = 0; i < PIPES && at < 0; i++) if (pipes[i].state == FREE) at = i;
            if (at >= 0) pipes[at].h = door, pipes[at].state = NEW;
            ReleaseSRWLockExclusive(&plock);
            if (at < 0) CloseHandle(door);
            else post(T_LISTEN, 0);
            door = INVALID_HANDLE_VALUE;
        }
        if (door == INVALID_HANDLE_VALUE) door = instance(0);
        AcquireSRWLockExclusive(&plock);
        for (int i = 0; i < PIPES; i++) {
            if (!pipes[i].reading) ResetEvent(pipes[i].in.hEvent);
            if (!pipes[i].writing) ResetEvent(pipes[i].out.hEvent);
            if (pipes[i].state != FREE && serve(&pipes[i])) post(T_CLIENT, (unsigned)i);
        }
        ReleaseSRWLockExclusive(&plock);
    }
    /* the last answers: a pipe that closes forgets what was not read yet */
    for (int t = 0, left = 1; t < 50 && left; t++) {
        left = 0;
        AcquireSRWLockExclusive(&plock);
        for (int i = 0; i < PIPES; i++) if (pipes[i].state == OPEN) {
            DWORD k = 0;
            serve(&pipes[i]);
            if (pipes[i].writing || pipes[i].olen) left = 1;
            else if (!pipes[i].eof && PeekNamedPipe(pipes[i].h, 0, 0, 0, &k, 0)) left |= t < 10; /* time to read it */
        }
        ReleaseSRWLockExclusive(&plock);
        if (left) Sleep(20);
    }
    return 0;
}
int pipe_open(const char *name)
{
    pipe_name = wide(name);
    HANDLE h = instance(1);
    if (h == INVALID_HANDLE_VALUE) return win_note("pipe", GetLastError()), -1;
    kick = CreateEventW(0, FALSE, FALSE, 0), stop_pipes = CreateEventW(0, TRUE, FALSE, 0);
    for (int i = 0; i < PIPES; i++) pipes[i].in.hEvent = CreateEventW(0, TRUE, FALSE, 0), pipes[i].out.hEvent = CreateEventW(0, TRUE, FALSE, 0);
    pipe_thread = CreateThread(0, 0, pipes_loop, h, 0, 0);
    return pipe_thread ? 0 : -1;
}
static void pipes_end(void)
{
    if (!pipe_thread) return;
    SetEvent(stop_pipes), WaitForSingleObject(pipe_thread, 2000);
}
int pipe_accept(void)
{
    int at = -1;
    AcquireSRWLockExclusive(&plock);
    for (int i = 0; i < PIPES && at < 0; i++) if (pipes[i].state == NEW) pipes[at = i].state = OPEN;
    ReleaseSRWLockExclusive(&plock);
    if (at >= 0) SetEvent(kick);
    return at;
}
int pipe_read(int c, void *b, size_t cap)
{
    struct client_pipe *p = &pipes[c];
    int n = -1, more = 0;
    AcquireSRWLockExclusive(&plock);
    if (p->state == OPEN && p->iat < p->ilen) {
        n = p->ilen - p->iat;
        if ((size_t)n > cap) n = (int)cap, more = 1;
        memcpy(b, p->ib + p->iat, (size_t)n), p->iat += n;
    } else if (p->eof) n = 0;
    ReleaseSRWLockExclusive(&plock);
    if (n < 0) errno = EAGAIN;
    else if (more) post(T_CLIENT, (unsigned)c);
    else SetEvent(kick);
    return n;
}
int pipe_send(int c, const void *b, size_t n)
{
    struct client_pipe *p = &pipes[c];
    char *o = 0;
    AcquireSRWLockExclusive(&plock);
    if (p->state == OPEN && !p->eof && p->olen + n <= OUT_MAX && (o = realloc(p->ob, p->olen + n))) memcpy(o + p->olen, b, n), p->ob = o, p->olen += n;
    ReleaseSRWLockExclusive(&plock);
    SetEvent(kick);
    return o ? (int)n : -1;
}
void pipe_close(int c)
{
    AcquireSRWLockExclusive(&plock);
    if (pipes[c].state != FREE) pipes[c].state = CLOSING;
    ReleaseSRWLockExclusive(&plock);
    SetEvent(kick);
}

/* who is at the other end */
unsigned long pipe_program(int c)
{
    ULONG pid = 0;
    return GetNamedPipeClientProcessId(pipes[c].h, &pid) ? pid : 0;
}
/* Whether it runs as administrator now, and not only could: Windows asked the
 * person. The pipe lets the service learn that, and no more (link.h). */
int pipe_admin(int c)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD n = sizeof sid;
    HANDLE t = 0;
    BOOL is = FALSE;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, 0, sid, &n) || !ImpersonateNamedPipeClient(pipes[c].h)) return 0;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &t) || !CheckTokenMembership(t, sid, &is)) is = FALSE;
    if (t) CloseHandle(t);
    if (!RevertToSelf()) ExitProcess(1); /* never go on as somebody else */
    return is;
}

/* ---- the other end, for the command line */
static HANDLE srv = INVALID_HANDLE_VALUE;
int srv_open(const char *name)
{
    wchar_t *w = wide(name);
    DWORD e = 0;
    for (int t = 0; t < 100 && (srv = elo_link(w)) == INVALID_HANDLE_VALUE; t++) {
        e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND && t % 20 == 0) e = elo_start(); /* nobody is using Elo: it is not running */
        if (e && e != ERROR_FILE_NOT_FOUND && e != ERROR_PIPE_BUSY && e != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) break;
        Sleep(100);
    }
    free(w);
    if (srv != INVALID_HANDLE_VALUE) return 0;
    fprintf(stderr, "elo: the service does not answer: %s\n", sys_error(-(int)(SYS_ERROR + e)));
    return -1;
}
int srv_send(const char *b)
{
    OVERLAPPED o = {.hEvent = CreateEventW(0, TRUE, FALSE, 0)};
    DWORD n;
    int ok = (WriteFile(srv, b, (DWORD)strlen(b), 0, &o) || GetLastError() == ERROR_IO_PENDING) && GetOverlappedResult(srv, &o, &n, TRUE);
    CloseHandle(o.hEvent);
    return ok ? 0 : -1;
}
int srv_recv(char *b, size_t cap, int ms)
{
    static OVERLAPPED o;
    static char in[8192];
    static int reading;
    static DWORD n, at;
    if (at == n) {
        if (!o.hEvent) o.hEvent = CreateEventW(0, TRUE, FALSE, 0);
        if (!reading) {
            ResetEvent(o.hEvent);
            if (!ReadFile(srv, in, sizeof in, 0, &o) && GetLastError() != ERROR_IO_PENDING) return 0;
        }
        reading = 1;
        if (WaitForSingleObject(o.hEvent, ms < 0 ? INFINITE : (DWORD)ms) != WAIT_OBJECT_0) return -1;
        reading = 0, at = n = 0;
        if (!GetOverlappedResult(srv, &o, &n, FALSE) || !n) return n = 0, 0;
    }
    size_t k = n - at < cap ? n - at : cap;
    memcpy(b, in + at, k), at += (DWORD)k;
    return (int)k;
}
void srv_show(const char *b, size_t n)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD m, k;
    fflush(stdout);
    if (GetConsoleMode(h, &m)) { /* a console shows UTF-8 only in this way */
        int wn = MultiByteToWideChar(CP_UTF8, 0, b, (int)n, 0, 0);
        wchar_t *w = malloc((size_t)(wn + 1) * sizeof *w);
        if (w) MultiByteToWideChar(CP_UTF8, 0, b, (int)n, w, wn), WriteConsoleW(h, w, (DWORD)wn, &k, 0), free(w);
    } else fwrite(b, 1, n, stdout), fflush(stdout);
}

/* ------------------------------- the child process, with fewer rights */
static HANDLE job, helper_out, helper_thread;
static SRWLOCK hlock = SRWLOCK_INIT;
static char hbuf[4096];
static int hlen, hend;

static DWORD WINAPI helper_loop(void *h)
{
    char b[512];
    DWORD n;
    while (ReadFile(h, b, sizeof b, &n, 0) && n) {
        AcquireSRWLockExclusive(&hlock);
        if (hlen + (int)n <= (int)sizeof hbuf) memcpy(hbuf + hlen, b, n), hlen += (int)n;
        ReleaseSRWLockExclusive(&hlock);
        post(T_HELPER, 0);
    }
    AcquireSRWLockExclusive(&hlock);
    hend = 1;
    ReleaseSRWLockExclusive(&hlock);
    post(T_HELPER, 0);
    return 0;
}
int helper_read(void *b, size_t cap)
{
    int n = -1;
    AcquireSRWLockExclusive(&hlock);
    if (hlen) n = hlen < (int)cap ? hlen : (int)cap, memcpy(b, hbuf, (size_t)n), memmove(hbuf, hbuf + n, (size_t)(hlen -= n));
    else if (hend) n = 0;
    int more = n > 0 && (hlen || hend);
    ReleaseSRWLockExclusive(&hlock);
    if (n < 0) errno = EAGAIN;
    if (more) post(T_HELPER, 0);
    return n;
}
void helper_kill(void)
{
    if (job) TerminateJobObject(job, 1), CloseHandle(job), job = 0;
    if (helper_thread) WaitForSingleObject(helper_thread, INFINITE), CloseHandle(helper_thread), helper_thread = 0;
    if (helper_out) CloseHandle(helper_out), helper_out = 0;
}
/* until it ends by itself */
void helper_wait(int ms) { if (helper_thread) WaitForSingleObject(helper_thread, (DWORD)ms); }
int helper_spawn(uint16_t port, const char *stun, const char *what)
{
    SECURITY_ATTRIBUTES sa = {.nLength = sizeof sa, .bInheritHandle = TRUE};
    HANDLE in, token = 0, own = 0;
    PROCESS_INFORMATION pi;
    wchar_t exe[MAX_PATH * 2], *cmd, *st = wide(stun), *wh = wide(what);
    SIZE_T size = 0;
    helper_kill();
    hlen = hend = 0;
    GetModuleFileNameW(0, exe, MAX_PATH * 2);
    if (!CreatePipe(&helper_out, &in, &sa, 0)) return free(st), free(wh), -1;
    SetHandleInformation(helper_out, HANDLE_FLAG_INHERIT, 0);
    /* as LocalService, or in the tests as who runs them, and without the privileges: it can do next to nothing */
    if (!LogonUserW(L"LocalService", L"NT AUTHORITY", 0, LOGON32_LOGON_SERVICE, LOGON32_PROVIDER_DEFAULT, &own) &&
        !OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY, &own)) own = 0;
    if (own && !CreateRestrictedToken(own, DISABLE_MAX_PRIVILEGE, 0, 0, 0, 0, 0, 0, &token)) token = 0;
    if (own) CloseHandle(own);
    InitializeProcThreadAttributeList(0, 1, 0, &size);
    STARTUPINFOEXW si = {.StartupInfo = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = in}, .lpAttributeList = malloc(size)};
    size_t cap = wcslen(exe) + wcslen(st) + wcslen(wh) + 40;
    cmd = malloc(cap * sizeof *cmd);
    int ok = 0;
    if (cmd && token && si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size)) {
        _snwprintf(cmd, cap, L"\"%ls\" helper %u \"%ls\" \"%ls\"", exe, port, st, wh);
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &in, sizeof in, 0, 0);
        ok = CreateProcessAsUserW(token, exe, cmd, 0, 0, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, 0, 0, &si.StartupInfo, &pi);
        if (!ok) win_note("helper", GetLastError());
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(cmd), free(st), free(wh), free(si.lpAttributeList), CloseHandle(in);
    if (token) CloseHandle(token);
    if (!ok) return CloseHandle(helper_out), helper_out = 0, -1;
    /* it ends with this program, starts nothing and keeps to a little memory */
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l = {.BasicLimitInformation = {.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION, .ActiveProcessLimit = 1}, .ProcessMemoryLimit = 64 << 20};
    job = CreateJobObjectW(0, 0);
    if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &l, sizeof l), AssignProcessToJobObject(job, pi.hProcess);
    helper_thread = CreateThread(0, 65536, helper_loop, helper_out, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return 0;
}

/* --------------------------------------------- what Windows asks of a service */
static SERVICE_STATUS_HANDLE status_h;
static void report(DWORD state)
{
    SERVICE_STATUS s = {.dwServiceType = SERVICE_WIN32_OWN_PROCESS, .dwCurrentState = state,
                        .dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_POWEREVENT : 0,
                        .dwWaitHint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0 : 10000};
    SetServiceStatus(status_h, &s);
}
static DWORD WINAPI control(DWORD what, DWORD type, void *d, void *c)
{
    (void)d, (void)c;
    if (what == SERVICE_CONTROL_STOP || what == SERVICE_CONTROL_SHUTDOWN) return report(SERVICE_STOP_PENDING), post(T_SIG, 0), NO_ERROR;
    if (what == SERVICE_CONTROL_POWEREVENT && type == PBT_APMRESUMEAUTOMATIC) post(T_NL, 0); /* awake again, maybe somewhere else */
    return what == SERVICE_CONTROL_INTERROGATE || what == SERVICE_CONTROL_POWEREVENT ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}
static int args;
static char **arg;
/* what an update could not delete, because it was still running. Not while the
 * installer is open: it goes back to these files when something fails. */
static void forget_old(void)
{
    WIN32_FIND_DATAW f;
    wchar_t p[MAX_PATH * 3];
    HANDLE setup = OpenMutexW(SYNCHRONIZE, FALSE, L"Global\\EloSetup");
    if (setup) {
        CloseHandle(setup);
        return;
    }
    path(p, MAX_PATH * 3, L"*.old");
    HANDLE h = FindFirstFileW(p, &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do path(p, MAX_PATH * 3, f.cFileName), DeleteFileW(p);
    while (FindNextFileW(h, &f));
    FindClose(h);
}
static void WINAPI service_main(DWORD n, wchar_t **a)
{
    (void)n, (void)a;
    status_h = RegisterServiceCtrlHandlerExW(ELO_SERVICE, control, 0);
    if (!status_h) return;
    report(SERVICE_START_PENDING);
    if (port_start()) return report(SERVICE_STOPPED);
    report(SERVICE_RUNNING);
    forget_old();
    elo_main(args, arg);
    forget_old(); /* after an update they were still running at the start */
    pipes_end();
    report(SERVICE_STOPPED);
}

/* -------------------------------------------------- install, uninstall */
static int complain(const char *what)
{
    fprintf(stderr, "elo: %s: %s\n", what, sys_error(-(int)(SYS_ERROR + GetLastError())));
    return 1;
}
/* a folder only for SYSTEM and administrators: the key of this PC is inside */
static int private_dir(const wchar_t *p)
{
    SECURITY_ATTRIBUTES a = {.nLength = sizeof a};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)", SDDL_REVISION_1, &a.lpSecurityDescriptor, 0)) return -1;
    int ok = CreateDirectoryW(p, &a);
    if (!ok && GetLastError() == ERROR_ALREADY_EXISTS) { /* from before: the same rights again */
        BOOL has, def;
        PACL d;
        GetSecurityDescriptorDacl(a.lpSecurityDescriptor, &has, &d, &def);
        ok = !SetNamedSecurityInfoW((wchar_t *)p, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, 0, 0, d, 0);
    }
    LocalFree(a.lpSecurityDescriptor);
    return ok ? 0 : -1;
}
static int stop_service(SC_HANDLE s)
{
    SERVICE_STATUS st = {0};
    ControlService(s, SERVICE_CONTROL_STOP, &st);
    for (int i = 0; i < 150; i++) {
        if (!QueryServiceStatus(s, &st) || st.dwCurrentState == SERVICE_STOPPED) return 0;
        Sleep(100);
    }
    return -1;
}
/* The entry in the Start menu of everybody. It has the name that the programs
 * give themselves: the taskbar and the notifications of Windows use it. */
static int shortcut(int wanted)
{
    static const PROPERTYKEY id = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5}; /* System.AppUserModel.ID */
    wchar_t *menu = 0, lnk[MAX_PATH * 2], exe[MAX_PATH * 2];
    IShellLinkW *l = 0;
    IPropertyStore *s = 0;
    IPersistFile *f = 0;
    PROPVARIANT v = {.vt = VT_LPWSTR, .pwszVal = ELO_APP_ID};
    if (SHGetKnownFolderPath(&FOLDERID_CommonPrograms, 0, 0, &menu)) return -1;
    _snwprintf(lnk, MAX_PATH * 2 - 1, L"%ls\\Elo.lnk", menu), lnk[MAX_PATH * 2 - 1] = 0;
    CoTaskMemFree(menu), path(exe, MAX_PATH * 2, L"elo.exe");
    if (!wanted) return DeleteFileW(lnk) ? 0 : -1;
    int ok = !CoCreateInstance(&CLSID_ShellLink, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&l) &&
             !l->lpVtbl->SetPath(l, exe) && !l->lpVtbl->SetWorkingDirectory(l, dir_w) &&
             !l->lpVtbl->QueryInterface(l, &IID_IPropertyStore, (void **)&s) && !s->lpVtbl->SetValue(s, &id, &v) && !s->lpVtbl->Commit(s) &&
             !l->lpVtbl->QueryInterface(l, &IID_IPersistFile, (void **)&f) && !f->lpVtbl->Save(f, lnk, TRUE);
    if (f) f->lpVtbl->Release(f);
    if (s) s->lpVtbl->Release(s);
    if (l) l->lpVtbl->Release(l);
    return ok ? 0 : -1;
}
/* While a file of a friend comes in, the window waits for a connection, and
 * Windows asks the person about every program that does. This is the answer
 * of the installer, and only for the addresses of Elo. */
static int window_rule(int wanted)
{
    static const GUID policy = {0xe2b3c97f, 0x6ae1, 0x41ac, {0x81, 0x7a, 0xf6, 0xf9, 0x21, 0x66, 0xd7, 0xdd}},
                      i_policy = {0x98325047, 0xc671, 0x4174, {0x8d, 0x81, 0xde, 0xfc, 0xd3, 0xf0, 0x31, 0x86}},
                      rule = {0x2c5bc43e, 0x3369, 0x4c33, {0xab, 0x0c, 0xbe, 0x94, 0x69, 0x67, 0x7a, 0xf4}},
                      i_rule = {0xaf230d27, 0xbaba, 0x4e42, {0xac, 0xed, 0xf5, 0x24, 0xf2, 0x2c, 0xfc, 0xe2}};
    INetFwPolicy2 *w = 0;
    INetFwRules *all = 0;
    INetFwRule *r = 0;
    wchar_t exe[MAX_PATH * 2];
    path(exe, MAX_PATH * 2, L"elo-window.exe");
    BSTR name = SysAllocString(L"Elo, files from friends"), program = SysAllocString(exe), here = SysAllocString(L"10.66.0.0/255.255.0.0"),
         about = SysAllocString(L"Files that you accepted from a friend, inside the network of Elo.");
    int ok = !CoCreateInstance(&policy, 0, CLSCTX_INPROC_SERVER, &i_policy, (void **)&w) && !w->lpVtbl->get_Rules(w, &all);
    for (int i = 0; ok && i < 9 && !all->lpVtbl->Item(all, name, &r); i++) r->lpVtbl->Release(r), r = 0, all->lpVtbl->Remove(all, name);
    if (ok && wanted)
        ok = !CoCreateInstance(&rule, 0, CLSCTX_INPROC_SERVER, &i_rule, (void **)&r) && !r->lpVtbl->put_Name(r, name) && !r->lpVtbl->put_Description(r, about) &&
             !r->lpVtbl->put_ApplicationName(r, program) && !r->lpVtbl->put_Protocol(r, IPPROTO_TCP) && !r->lpVtbl->put_LocalAddresses(r, here) &&
             !r->lpVtbl->put_Direction(r, NET_FW_RULE_DIR_IN) && !r->lpVtbl->put_Profiles(r, NET_FW_PROFILE2_ALL) && !r->lpVtbl->put_Action(r, NET_FW_ACTION_ALLOW) &&
             !r->lpVtbl->put_Enabled(r, VARIANT_TRUE) && !all->lpVtbl->Add(all, r);
    if (r) r->lpVtbl->Release(r);
    if (all) all->lpVtbl->Release(all);
    if (w) w->lpVtbl->Release(w);
    SysFreeString(name), SysFreeString(program), SysFreeString(here), SysFreeString(about);
    return ok ? 0 : -1;
}
/* "Start With Windows" of everybody who turned it on and is here now, and
 * what the window of each one remembers */
static void forget_people(int purge)
{
    wchar_t who[200], key[320];
    for (DWORD i = 0;; i++) {
        DWORD n = 200;
        if (RegEnumKeyExW(HKEY_USERS, i, who, &n, 0, 0, 0, 0)) return;
        _snwprintf(key, 319, L"%ls\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", who), key[319] = 0;
        RegDeleteKeyValueW(HKEY_USERS, key, L"Elo");
        _snwprintf(key, 319, L"%ls\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", who), key[319] = 0;
        RegDeleteKeyValueW(HKEY_USERS, key, L"Elo");
        _snwprintf(key, 319, L"%ls\\Software\\elo", who), key[319] = 0;
        if (purge) RegDeleteTreeW(HKEY_USERS, key);
    }
}
static int install(void)
{
    static wchar_t about[] = L"Private network between friends, directly from PC to PC. Runs only while Elo is open.";
    wchar_t cmd[MAX_PATH * 2 + 20], data[MAX_PATH * 2];
    path(data, MAX_PATH * 2, L"Data");
    if (private_dir(data)) return complain("Data");
    _snwprintf(cmd, MAX_PATH * 2 + 19, L"\"%lselod.exe\" service", dir_w), cmd[MAX_PATH * 2 + 19] = 0;
    SC_HANDLE m = OpenSCManagerW(0, 0, SC_MANAGER_CREATE_SERVICE | SC_MANAGER_CONNECT);
    if (!m) return complain("services");
    SC_HANDLE s = 0;
    for (int t = 0; !s && t < 50; t++) { /* right after an uninstall the old one may need a moment to go away */
        s = CreateServiceW(m, ELO_SERVICE, L"Elo VPN", SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, cmd, 0, 0, L"Nsi\0Tcpip\0", 0, 0);
        if (s || GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE) break;
        Sleep(100);
        SetLastError(ERROR_SERVICE_MARKED_FOR_DELETE);
    }
    if (!s && GetLastError() == ERROR_SERVICE_EXISTS) {
        s = OpenServiceW(m, ELO_SERVICE, SERVICE_ALL_ACCESS);
        if (s) stop_service(s), ChangeServiceConfigW(s, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, cmd, 0, 0, L"Nsi\0Tcpip\0", 0, 0, L"Elo VPN");
    }
    if (!s) return complain("service");
    SERVICE_DESCRIPTIONW d = {about};
    ChangeServiceConfig2W(s, SERVICE_CONFIG_DESCRIPTION, &d);
    /* as usual, plus: the person at the screen may start it */
    PSECURITY_DESCRIPTOR sd;
    int ok = ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWRPLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)", SDDL_REVISION_1, &sd, 0) &&
             SetServiceObjectSecurity(s, DACL_SECURITY_INFORMATION, sd);
    if (!ok) complain("service rights");
    CloseServiceHandle(s), CloseServiceHandle(m);
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    if (ok && shortcut(1)) fprintf(stderr, "elo: no entry in the Start menu\n");
    if (ok && window_rule(1)) fprintf(stderr, "elo: no rule in Windows Firewall, it will ask when a file comes\n");
    CoUninitialize();
    return !ok;
}
/* The icon of each person sees that the service is gone, and closes with its
 * window. A program that is still running cannot be opened to write. */
static void wait_closed(void)
{
    static const wchar_t *const names[] = {L"elo-window.exe", L"elo.exe"};
    wchar_t p[MAX_PATH * 2];
    for (int i = 0, k = 0; i < 90 && k < 2;) {
        path(p, MAX_PATH * 2, names[k]);
        HANDLE f = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f), k++;
        else if (GetLastError() == ERROR_FILE_NOT_FOUND) k++;
        else i++, Sleep(100);
    }
}
static int uninstall(int purge)
{
    SC_HANDLE m = OpenSCManagerW(0, 0, SC_MANAGER_CONNECT), s = m ? OpenServiceW(m, ELO_SERVICE, SERVICE_ALL_ACCESS) : 0;
    if (s) { /* turned off first, so that nobody starts it again */
        ChangeServiceConfigW(s, SERVICE_NO_CHANGE, SERVICE_DISABLED, SERVICE_NO_CHANGE, 0, 0, 0, 0, 0, 0, 0);
        stop_service(s), DeleteService(s), CloseServiceHandle(s);
    }
    if (m) CloseServiceHandle(m);
    CoInitializeEx(0, COINIT_APARTMENTTHREADED), shortcut(0), window_rule(0), CoUninitialize();
    wait_closed(), forget_people(purge); /* in this order: a window that closes writes where it was */
    /* the driver too, unless another program is using it */
    HMODULE w = LoadLibraryExW(L"wintun.dll", 0, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    BOOL (WINAPI *del)(void) = 0;
    FARPROC p = w ? GetProcAddress(w, "WintunDeleteDriver") : 0;
    memcpy(&del, &p, sizeof p);
    if (del) del();
    return 0;
}

/* -------------------------------------------------------------- update */
static int sha256(const wchar_t *file, char hex[65])
{
    BCRYPT_ALG_HANDLE a = 0;
    BCRYPT_HASH_HANDLE h = 0;
    uint8_t d[32], *b = malloc(65536);
    DWORD n = 0;
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    int ok = b && f != INVALID_HANDLE_VALUE && !BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, 0, 0) && !BCryptCreateHash(a, &h, 0, 0, 0, 0, 0);
    while (ok && (ok = ReadFile(f, b, 65536, &n, 0)) && n) ok = !BCryptHashData(h, b, n, 0);
    ok = ok && !BCryptFinishHash(h, d, 32, 0);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", ok ? d[i] : 0);
    if (h) BCryptDestroyHash(h);
    if (a) BCryptCloseAlgorithmProvider(a, 0);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    free(b);
    return ok ? 0 : -1;
}
static int barred(DWORD e) { return e == ERROR_VIRUS_INFECTED || e == ERROR_VIRUS_DELETED; }
static long version(const char *s)
{
    long v = 0;
    for (int i = 0; i < 3; i++) {
        long n = strtol(s, (char **)&s, 10);
        if (n < 0 || n > 999) return -1;
        v = v * 1000 + n;
        if (*s == '.') s++;
    }
    return v;
}
/* The files were downloaded by a program without rights, and this one has
 * them all: nothing is believed until it is in a folder only administrators
 * can write to and its signature was checked there. */
static int update(const wchar_t *from)
{
    static const char *const names[] = {"SHA256SUMS", "SHA256SUMS.sig"};
    wchar_t to[MAX_PATH * 2], a[MAX_PATH * 3], b[MAX_PATH * 3];
    static uint8_t sums[65536];
    uint8_t sig[65], k[32];
    char hex[65], setup[120] = "", want[65] = "";
    int r = 1;
    path(to, MAX_PATH * 2, L"Data\\update");
    if (private_dir(to)) return complain("Data");
    for (int i = 0; i < 2; i++) {
        _snwprintf(a, MAX_PATH * 3 - 1, L"%ls\\%hs", from, names[i]), _snwprintf(b, MAX_PATH * 3 - 1, L"%ls\\%hs", to, names[i]);
        a[MAX_PATH * 3 - 1] = b[MAX_PATH * 3 - 1] = 0;
        if (!CopyFileW(a, b, FALSE)) return complain(names[i]);
    }
    char *base = utf8(to), p[MAX_PATH * 4];
    snprintf(p, sizeof p, "%s\\SHA256SUMS", base);
    FILE *f = fopen(p, "r");
    size_t n = f ? fread(sums, 1, sizeof sums - 1, f) : 0;
    if (f) fclose(f);
    snprintf(p, sizeof p, "%s\\SHA256SUMS.sig", base);
    f = fopen(p, "r");
    size_t m = f ? fread(sig, 1, sizeof sig, f) : 0;
    if (f) fclose(f);
    for (int i = 0; i < 32; i++) k[i] = 0;
    if (strlen(ELO_UPDATE_KEY) == 64) for (unsigned i = 0, v; i < 32; i++) if (sscanf(ELO_UPDATE_KEY + 2 * i, "%2x", &v) == 1) k[i] = (uint8_t)v;
    if (!n || m != 64 || crypto_ed25519_check(sig, k, sums, n)) return fprintf(stderr, "elo: the signature is not valid\n"), 1;
    /* the line of the installer: hash, two spaces, name */
    for (char *l = (char *)sums; *l; l += strcspn(l, "\n"), l += *l == '\n') {
        char h[65], nm[120];
        if (sscanf(l, "%64[0-9a-f] %*[ *]%119[A-Za-z0-9._-]", h, nm) == 2 || sscanf(l, "%64[0-9a-f] %119[A-Za-z0-9._-]", h, nm) == 2)
            if (!strncmp(nm, "elo-vpn-", 8) && strlen(nm) > 18 && !strcmp(nm + strlen(nm) - 18, "-windows-setup.exe")) strcpy(setup, nm), strcpy(want, h);
    }
    if (!*setup) return fprintf(stderr, "elo: there is no installer for Windows in this version\n"), 1;
    if (version(setup + 8) <= version(ELO_VERSION)) return fprintf(stderr, "elo: this version is not newer\n"), 1;
    _snwprintf(a, MAX_PATH * 3 - 1, L"%ls\\%hs", from, setup), _snwprintf(b, MAX_PATH * 3 - 1, L"%ls\\%hs", to, setup);
    if (!CopyFileW(a, b, FALSE)) return barred(GetLastError()) ? ELO_BARRED : complain(setup);
    if (sha256(b, hex) || strcmp(hex, want)) {
        fprintf(stderr, "elo: %s is damaged\n", setup);
        HANDLE h = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        else if (barred(GetLastError()) || GetLastError() == ERROR_FILE_NOT_FOUND) r = ELO_BARRED; /* it was whole when it was copied */
    } else {
        STARTUPINFOW si = {.cb = sizeof si};
        PROCESS_INFORMATION pi;
        DWORD code = 1;
        wchar_t cmd[MAX_PATH * 3 + 20];
        _snwprintf(cmd, MAX_PATH * 3 + 19, L"\"%ls\" /S /UPDATE", b), cmd[MAX_PATH * 3 + 19] = 0;
        if (!CreateProcessW(b, cmd, 0, 0, FALSE, 0, 0, to, &si, &pi)) r = barred(GetLastError()) ? ELO_BARRED : complain(setup);
        else {
            WaitForSingleObject(pi.hProcess, INFINITE), GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
            r = code == ELO_BARRED ? ELO_BARRED : code != 0;
            if (r) fprintf(stderr, "elo: the installer ended with %lu\n", code);
        }
    }
    DeleteFileW(b);
    return r;
}

/* ---------------------------------------------------------------- main */
int main(void)
{
    int n, r;
    wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
    char **a = calloc((size_t)n + 1, sizeof *a);
    if (!w || !a) return 1;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY x = {.DisableExtensionPoints = 1};
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY i = {.NoRemoteImages = 1, .NoLowMandatoryLabelImages = 1};
    SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &x, sizeof x);
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &i, sizeof i);
    _set_fmode(_O_BINARY), _setmode(1, _O_BINARY), _setmode(2, _O_BINARY);
    for (int k = 0; k < n; k++) a[k] = utf8(w[k]);
    find_dir();
    if (n > 1 && !strcmp(a[1], "service")) { /* options may follow, for the tests */
        static wchar_t name[] = ELO_SERVICE;
        SERVICE_TABLE_ENTRYW t[] = {{name, service_main}, {0, 0}};
        as_service = 1, args = n - 1, arg = a + 1;
        return !StartServiceCtrlDispatcherW(t);
    }
    if (n == 2 && !strcmp(a[1], "install")) return install();
    if ((n == 2 || (n == 3 && !strcmp(a[2], "purge"))) && !strcmp(a[1], "uninstall")) return uninstall(n == 3);
    if (n == 3 && !strcmp(a[1], "update")) return update(w[2]);
    if (n == 2 && !strcmp(a[1], "hands")) return admin_main();
    if (port_start()) return 1;
    if (n == 5 && !strcmp(a[1], "helper")) return helper_run(1, (uint16_t)atoi(a[2]), a[3], a[4]), 0;
    r = elo_main(n, a);
    pipes_end();
    return r;
}
