/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* admin.c: a friend uses this PC as administrator.
 *
 * Windows lets no program of the person touch one that runs as administrator,
 * nor see and answer the question for that permission. The window of Elo is such
 * a program, so a friend who uses this PC stops there. While the person allows
 * more than that, the service starts this helper in their session. It presses
 * what the window tells it to, shows the question, and notices whoever sits
 * there also where the window hears nothing.
 *
 * It is SYSTEM, since the desktop of the question opens to nobody else, but
 * without the privileges of SYSTEM. It knows nothing of the network or of the
 * friend, starts no program, and ends with the use of the PC. Of that desktop it
 * serves the question and nothing else: the lock screen, the passwords there and
 * Ctrl, Alt and Del stay with whoever sits at the PC. */
#include "port.h"
#include "admin.h"
#include "touch.h"
#include <wtsapi32.h>

/* ---------------------------------------------------------- the service */
static HANDLE job, helper;

void admin_stop(void)
{
    if (job) TerminateJobObject(job, 0), CloseHandle(job), job = 0;
    if (helper) CloseHandle(helper), helper = 0;
}
int admin_runs(void) { return helper && WaitForSingleObject(helper, 0) == WAIT_TIMEOUT; }

static HANDLE token_for(DWORD session)
{
    HANDLE own = 0, there = 0, less = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &own)) return 0;
    if (!DuplicateTokenEx(own, TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID, 0, SecurityImpersonation, TokenPrimary, &there)) there = 0;
    if (!there || !SetTokenInformation(there, TokenSessionId, &session, sizeof session) || !CreateRestrictedToken(there, DISABLE_MAX_PRIVILEGE, 0, 0, 0, 0, 0, 0, &less)) less = 0;
    if (!less) win_note("admin token", GetLastError());
    if (there) CloseHandle(there);
    CloseHandle(own);
    return less;
}
/* suspended, and in a job: it ends with the service, and starts nothing */
static int spawn(DWORD session, HANDLE in, HANDLE out, PROCESS_INFORMATION *pi)
{
    HANDLE two[] = {in, out}, token = token_for(session);
    wchar_t exe[MAX_PATH * 2], cmd[MAX_PATH * 2 + 20], desk[] = L"winsta0\\default";
    SIZE_T size = 0;
    int ok = 0;
    if (!token) return -1;
    GetModuleFileNameW(0, exe, MAX_PATH * 2), _snwprintf(cmd, MAX_PATH * 2 + 19, L"\"%ls\" hands", exe), cmd[MAX_PATH * 2 + 19] = 0;
    InitializeProcThreadAttributeList(0, 1, 0, &size);
    STARTUPINFOEXW si = {.StartupInfo = {.cb = sizeof si, .lpDesktop = desk, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = in, .hStdOutput = out}, .lpAttributeList = malloc(size)};
    if (si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size)) {
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, two, sizeof two, 0, 0);
        ok = CreateProcessAsUserW(token, exe, cmd, 0, 0, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, 0, 0, &si.StartupInfo, pi);
        if (!ok) win_note("admin helper", GetLastError());
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    free(si.lpAttributeList), CloseHandle(token);
    if (!ok) return -1;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l = {.BasicLimitInformation = {.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION, .ActiveProcessLimit = 1}, .ProcessMemoryLimit = 400 << 20};
    helper = pi->hProcess, job = CreateJobObjectW(0, 0);
    if (job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &l, sizeof l) && AssignProcessToJobObject(job, helper)) return 0;
    win_note("admin job", GetLastError());
    return TerminateProcess(helper, 1), CloseHandle(pi->hThread), admin_stop(), -1;
}
/* A pipe in each direction. The window gets the numbers that they have there,
 * and may only write into one and read from the other. The first one takes some
 * seconds of orders: the window never waits for a helper that is busy. */
int admin_start(DWORD window, char *to, size_t cap)
{
    SECURITY_ATTRIBUTES sa = {.nLength = sizeof sa, .bInheritHandle = TRUE};
    HANDLE orders[2] = {0}, news[2] = {0}, a = 0, b = 0, me = GetCurrentProcess();
    wchar_t is[MAX_PATH * 2], want[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2, session;
    PROCESS_INFORMATION pi = {0};
    int ok = 0;
    admin_stop();
    HANDLE w = OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, window);
    /* no other program than the window that came with this service */
    GetModuleFileNameW(0, want, MAX_PATH * 2), wcscpy(wcsrchr(want, L'\\') + 1, L"elo-window.exe");
    if (w && QueryFullProcessImageNameW(w, 0, is, &n) && !_wcsicmp(is, want) && ProcessIdToSessionId(window, &session) &&
        CreatePipe(&orders[0], &orders[1], &sa, 1 << 16) && CreatePipe(&news[0], &news[1], &sa, 1 << 20) && !spawn(session, orders[0], news[1], &pi)) {
        ok = DuplicateHandle(me, orders[1], w, &a, FILE_WRITE_DATA | SYNCHRONIZE, FALSE, 0) && DuplicateHandle(me, news[0], w, &b, FILE_READ_DATA | SYNCHRONIZE, FALSE, 0);
        if (ok) snprintf(to, cap, "%llu %llu", (unsigned long long)(uintptr_t)a, (unsigned long long)(uintptr_t)b), ResumeThread(pi.hThread);
        else if (a) DuplicateHandle(w, a, 0, 0, 0, FALSE, DUPLICATE_CLOSE_SOURCE);
        CloseHandle(pi.hThread);
        if (!ok) admin_stop();
    } else if (w) win_note("admin window", GetLastError());
    for (int i = 0; i < 2; i++) {
        if (orders[i]) CloseHandle(orders[i]);
        if (news[i]) CloseHandle(news[i]);
    }
    if (w) CloseHandle(w);
    return ok ? 0 : -1;
}

/* ----------------------------------------------------------- the helper */
static HANDLE to_window;
static SRWLOCK whole = SRWLOCK_INIT;     /* one news after the other, also from two threads */
static volatile LONG desk = DESK_SHUT, turn; /* what is in front, as the window knows it; how often another desktop came */
static HWND volatile question;           /* of Windows, while it asks */

static void put(const void *b, size_t n)
{
    DWORD k;
    for (const char *p = b; n; p += k, n -= k) if (!WriteFile(to_window, p, (DWORD)n, &k, 0)) TerminateProcess(GetCurrentProcess(), 0); /* the window is gone */
}
static void inform(struct admin_news n, const void *rows, size_t size)
{
    AcquireSRWLockExclusive(&whole);
    put(&n, sizeof n);
    if (size) put(rows, size);
    ReleaseSRWLockExclusive(&whole);
}

/* ---- whoever sits there, as in hands_win.cpp */
static struct touch ear;
static void did(void *of, int alarm) { (void)of, inform((struct admin_news){ADMIN_TOUCHED, {alarm}}, 0, 0); }
static LRESULT CALLBACK hear(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m == WM_INPUT) touch_heard(&ear, (HRAWINPUT)b);
    if (m == WM_TIMER) touch_tick(&ear, a);
    if (m == WM_HOTKEY) did(0, 1);
    return DefWindowProcW(w, m, a, b);
}
static DWORD WINAPI listens(void *d) /* one thread for each desktop: its window cannot go to another */
{
    static const USHORT others[] = {4, 2, 5}; /* a finger, a pen, a touchpad */
    WNDCLASSW c = {.lpfnWndProc = hear, .hInstance = GetModuleHandleW(0), .lpszClassName = L"EloAdmin"};
    MSG m;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); /* it does little, and a game may use all of this PC */
    if (!SetThreadDesktop(d)) return 1;
    RegisterClassW(&c);
    HWND w = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, 0, c.hInstance, 0);
    if (!w) return 1;
    ear = (struct touch){.ear = w, .did = did, .x = -100000, .y = -100000};
    touch_listen(1, 2, w), touch_listen(1, 6, w);
    for (int i = 0; i < 3; i++) touch_listen(13, others[i], w);
    RegisterHotKey(w, 1, MOD_CONTROL | MOD_NOREPEAT, VK_F3); /* on the usual desktop the window has it already, and hears it over everything */
    while (GetMessageW(&m, 0, 0, 0) > 0) DispatchMessageW(&m);
    UnregisterHotKey(w, 1), DestroyWindow(w);
    return 0;
}

/* ---- what the friend sees and does while Windows asks */
static int locked(void) /* the first thing that Windows shows then is still on the usual desktop */
{
    LPWSTR b = 0;
    DWORD n = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &b, &n)) return 0;
    const WTSINFOEXW *x = (const WTSINFOEXW *)b;
    int r = n >= sizeof *x && x->Level == 1 && x->Data.WTSInfoExLevel1.SessionFlags == 0; /* WTS_SESSIONSTATE_LOCK */
    WTSFreeMemory(b);
    return r;
}
static int asks(HWND w) /* a window of the program that asks for the permission */
{
    wchar_t is[MAX_PATH], want[MAX_PATH + 20];
    DWORD pid = 0, n = MAX_PATH;
    GetWindowThreadProcessId(w, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return 0;
    int ok = QueryFullProcessImageNameW(p, 0, is, &n);
    CloseHandle(p), GetSystemDirectoryW(want, MAX_PATH), wcscat(want, L"\\consent.exe");
    return ok && !_wcsicmp(is, want);
}
static BOOL CALLBACK smallest(HWND w, LPARAM p) /* the other ones cover the screens behind it */
{
    HWND *best = (HWND *)p;
    RECT r, b = {0};
    if (!IsWindowVisible(w) || !GetWindowRect(w, &r) || r.right <= r.left || r.bottom <= r.top || !asks(w)) return TRUE;
    if (*best) GetWindowRect(*best, &b);
    if (!*best || (LONGLONG)(r.right - r.left) * (r.bottom - r.top) < (LONGLONG)(b.right - b.left) * (b.bottom - b.top)) *best = w;
    return TRUE;
}
static struct { HDC dc; HBITMAP map; HGDIOBJ old; uint8_t *now, *was; RECT r; } shot;
static void shot_end(void)
{
    if (shot.map) SelectObject(shot.dc, shot.old), DeleteObject(shot.map);
    if (shot.dc) DeleteDC(shot.dc);
    free(shot.was), memset(&shot, 0, sizeof shot);
}
static void picture(void)
{
    MONITORINFO m = {.cbSize = sizeof m};
    if (!GetMonitorInfoW(MonitorFromWindow(question, MONITOR_DEFAULTTOPRIMARY), &m)) return;
    const RECT r = m.rcMonitor;
    const int w = r.right - r.left, h = r.bottom - r.top;
    const size_t row = (size_t)w * 4;
    int a = 0, b = h, first = !shot.now || !EqualRect(&r, &shot.r);
    HDC s = GetDC(0);
    if (first) {
        BITMAPINFO i = {.bmiHeader = {.biSize = sizeof i.bmiHeader, .biWidth = w, .biHeight = -h, .biPlanes = 1, .biBitCount = 32}};
        shot_end();
        shot.r = r, shot.dc = CreateCompatibleDC(s), shot.map = CreateDIBSection(shot.dc, &i, DIB_RGB_COLORS, (void **)&shot.now, 0, 0), shot.was = malloc(row * (size_t)h);
        if (shot.map) shot.old = SelectObject(shot.dc, shot.map);
    }
    if (!shot.now || !shot.was) shot_end();
    else if (BitBlt(shot.dc, 0, 0, w, h, s, r.left, r.top, SRCCOPY)) {
        GdiFlush();
        while (!first && a < b && !memcmp(shot.now + (size_t)a * row, shot.was + (size_t)a * row, row)) a++;
        while (!first && b > a && !memcmp(shot.now + (size_t)(b - 1) * row, shot.was + (size_t)(b - 1) * row, row)) b--;
        const size_t at = (size_t)a * row, n = (size_t)(b - a) * row;
        if (n) memcpy(shot.was + at, shot.now + at, n), inform((struct admin_news){ADMIN_PICTURE, {r.left, r.top, r.right, r.bottom, a, b - a}}, shot.was + at, n);
    } else if (first) shot_end(); /* the first one has to be whole */
    ReleaseDC(0, s);
}
static void pointer(int first)
{
    static struct admin_news was;
    CURSORINFO c = {.cbSize = sizeof c};
    if (first) memset(&was, 0, sizeof was);
    if (!GetCursorInfo(&c) || (!c.flags && !c.hCursor)) return; /* until it moves there Windows does not know it */
    struct admin_news n = {ADMIN_POINTER, {c.ptScreenPos.x, c.ptScreenPos.y, (int32_t)c.flags, (int32_t)(intptr_t)c.hCursor}};
    if (memcmp(&n, &was, sizeof n)) was = n, inform(n, 0, 0);
}
static DWORD WINAPI watches(void *x)
{
    HDESK at = 0;
    HANDLE ears = 0;
    DWORD id = 0;
    ULONGLONG due = 0, looked = 0;
    int lock = 0;
    wchar_t was[64] = L"";
    (void)x;
    for (;; Sleep(desk == DESK_ASKS ? 15 : 30)) {
        wchar_t name[64] = L"";
        DWORD k;
        HDESK d = OpenInputDesktop(0, FALSE, GENERIC_ALL);
        if (d) GetUserObjectInformationW(d, UOI_NAME, name, sizeof name - sizeof *name, &k);
        const int other = *name && _wcsicmp(name, was) && SetThreadDesktop(d);
        if (other) {
            for (int i = 0; ears && i < 40 && WaitForSingleObject(ears, 50) == WAIT_TIMEOUT; i++) PostThreadMessageW(id, WM_QUIT, 0, 0);
            if (ears) CloseHandle(ears);
            if (at) CloseDesktop(at);
            at = d, wcscpy(was, name), ears = CreateThread(0, 0, listens, at, 0, &id);
        } else if (d) CloseDesktop(d);
        const int closed = !_wcsicmp(name, L"Winlogon");
        if (other || GetTickCount64() - looked > 200) lock = locked(), looked = GetTickCount64();
        if (closed && GetTickCount64() >= due) { /* and the question may be over while that desktop is still there */
            HWND q = 0;
            EnumDesktopWindows(at, smallest, (LPARAM)&q), question = q;
        }
        const LONG now = !*name || lock || (closed && !question) ? DESK_SHUT : closed ? DESK_ASKS : DESK_OPEN;
        const int first = now != desk;
        if (first) InterlockedExchange(&desk, now), inform((struct admin_news){ADMIN_DESK, {(int32_t)now}}, 0, 0);
        if (other) InterlockedIncrement(&turn); /* only now: the orders go nowhere before it is known what is there */
        if (now == DESK_ASKS) {
            pointer(first);
            if (first || GetTickCount64() >= due) picture(), due = GetTickCount64() + 50;
        } else {
            if (first) shot_end(), question = 0;
            due = 0;
        }
    }
    return 0;
}
/* ---- the orders */
static void press(const struct admin_order *o)
{
    static HDESK at;
    static LONG seen;
    INPUT i = {0};
    if (o->flags & ADMIN_KEY) {
        i.type = INPUT_KEYBOARD, i.ki.wVk = (WORD)o->x, i.ki.wScan = (WORD)o->y, i.ki.dwExtraInfo = THEIRS;
        i.ki.dwFlags = o->flags & (KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP | KEYEVENTF_SCANCODE);
    } else i.type = INPUT_MOUSE, i.mi.dx = o->x, i.mi.dy = o->y, i.mi.mouseData = o->data, i.mi.dwFlags = o->flags, i.mi.dwExtraInfo = THEIRS;
    for (int t = 0; t < 12 && desk != DESK_SHUT; t++, Sleep(10)) {
        if (seen != turn) { /* another desktop is in front, and it is known what is there */
            HDESK d = OpenInputDesktop(0, FALSE, GENERIC_ALL);
            seen = turn;
            if (d && SetThreadDesktop(d)) {
                if (at) CloseDesktop(at);
                at = d;
            } else if (d) CloseDesktop(d);
        }
        if (desk == DESK_ASKS && !IsWindowVisible(question)) return;
        if (SendInput(1, &i, sizeof i) == 1) return; /* else another one came just now */
    }
}
int admin_main(void)
{
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    struct admin_order o[64];
    DWORD n, have = 0;
    to_window = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE t = CreateThread(0, 0, watches, 0, 0, 0);
    if (!t) return 1;
    CloseHandle(t);
    while (ReadFile(in, (char *)o + have, (DWORD)sizeof o - have, &n, 0) && n) {
        DWORD k = 0;
        for (have += n; (k + 1) * sizeof *o <= have; k++) press(&o[k]);
        have -= k * (DWORD)sizeof *o, memmove(o, &o[k], have);
    }
    return 0;
}
