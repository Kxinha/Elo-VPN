// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The screen of Windows, with Windows.Graphics.Capture: any monitor or window,
// also games and what the graphics card draws, on Windows 10 version 1903 or
// newer. The sound comes from WASAPI (sound_win.h): all that the PC plays
// without Elo, so that nobody hears their own voice back, or only one program.
// For a friend who uses this PC from far away, SendInput moves the mouse and
// the keyboard, and the pointer goes apart from the picture. What belongs to the
// administrator is done by a helper, while the person allows it: win/admin.c.
#include "capture.h"
#include "audio.h"
#include "win/admin.h"
#include <QtWidgets>
#include <atomic>
#include <thread>
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <roapi.h>
#define ____FIReference_1_boolean_INTERFACE_DEFINED__ // here boolean is a BYTE, which is declared already
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wtsapi32.h>
using Microsoft::WRL::ComPtr;
namespace cap = ABI::Windows::Graphics::Capture;
namespace dx = ABI::Windows::Graphics::DirectX;

// from windows.graphics.directx.direct3d11.interop.h, which this compiler lacks
struct DECLSPEC_UUID("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1") DxgiAccess : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void **p) = 0;
};
static const IID DxgiAccessId = {0xA9B3D012, 0x3DF2, 0x4EE3, {0xB8, 0xD1, 0x86, 0x95, 0xF4, 0x57, 0xD3, 0xC1}};
// from newer headers: Windows 11 24H2 brings at most 60 pictures a second unless it is asked for more
struct DECLSPEC_UUID("67C0EA62-1F85-5061-925A-239BE0AC09CB") CaptureInterval : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(INT64 *) = 0; // in units of 100 ns
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(INT64) = 0;
};
static const IID CaptureIntervalId = {0x67C0EA62, 0x1F85, 0x5061, {0x92, 0x5A, 0x23, 0x9B, 0xE0, 0xAC, 0x09, 0xCB}};
static bool portuguese()
{
    QByteArray l = qgetenv("LANG");
    return l.isEmpty() ? PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_PORTUGUESE : l.startsWith("pt");
}
static QString T(const char *en, const char *por) { return QString::fromUtf8(portuguese() ? por : en); }

// The functions of the system that older versions of Windows do not have are
// looked for when they are needed: Elo itself has to start there too.
template <class F> static F look_up(const wchar_t *dll, const char *name)
{
    HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    FARPROC p = m ? GetProcAddress(m, name) : nullptr;
    F f = nullptr;
    static_assert(sizeof f == sizeof p, "a function");
    memcpy(&f, &p, sizeof p);
    return f;
}
template <class I> static ComPtr<I> factory(const wchar_t *name, REFIID iid)
{
    static auto get = look_up<decltype(&RoGetActivationFactory)>(L"combase.dll", "RoGetActivationFactory");
    static auto make = look_up<decltype(&WindowsCreateStringReference)>(L"combase.dll", "WindowsCreateStringReference");
    ComPtr<I> r;
    HSTRING_HEADER h;
    HSTRING s;
    if (get && make && SUCCEEDED(make(name, UINT32(wcslen(name)), &h, &s))) get(s, iid, reinterpret_cast<void **>(r.GetAddressOf()));
    return r;
}
#define FACTORY(I, name) factory<I>(name, __uuidof(I))
static const wchar_t *const ItemName = L"Windows.Graphics.Capture.GraphicsCaptureItem", *const PoolName = L"Windows.Graphics.Capture.Direct3D11CaptureFramePool",
                     *const SessionName = L"Windows.Graphics.Capture.GraphicsCaptureSession";

struct Apartment { // Qt made this thread one of the old kind; the others are free
    HRESULT r = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(r)) CoUninitialize(); }
};
bool Capture::possible(QString *why)
{
    boolean yes = FALSE;
    std::thread([&] {
        Apartment a;
        auto s = FACTORY(cap::IGraphicsCaptureSessionStatics, SessionName);
        auto i = FACTORY(IGraphicsCaptureItemInterop, ItemName);
        auto p = FACTORY(cap::IDirect3D11CaptureFramePoolStatics2, PoolName);
        if (!s || !i || !p || FAILED(s->IsSupported(&yes))) yes = FALSE;
    }).join();
    if (!yes && why) *why = T("Sharing the screen needs Windows 10 version 1903 or newer.", "Compartilhar a tela precisa do Windows 10 versão 1903 ou mais novo.");
    return yes;
}

// ------------------------------------------------------------ what can be shown
static QImage shrink(HDC from, int x, int y, int w, int h, HWND window)
{
    if (w < 1 || h < 1) return {};
    HDC mem = CreateCompatibleDC(from);
    BITMAPINFO b{};
    void *bits = nullptr;
    b.bmiHeader.biSize = sizeof b.bmiHeader, b.bmiHeader.biWidth = w, b.bmiHeader.biHeight = -h, b.bmiHeader.biPlanes = 1, b.bmiHeader.biBitCount = 32;
    HBITMAP map = CreateDIBSection(mem, &b, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage r;
    if (map && bits) {
        HGDIOBJ old = SelectObject(mem, map);
        BOOL ok = window ? PrintWindow(window, mem, 2 /* PW_RENDERFULLCONTENT */) : BitBlt(mem, 0, 0, w, h, from, x, y, SRCCOPY);
        GdiFlush();
        if (ok) r = QImage(static_cast<uchar *>(bits), w, h, w * 4, QImage::Format_RGB32).scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        SelectObject(mem, old);
    }
    if (map) DeleteObject(map);
    DeleteDC(mem);
    return r;
}
static BOOL CALLBACK add_monitor(HMONITOR m, HDC, LPRECT, LPARAM p)
{
    auto *l = reinterpret_cast<std::vector<Capture::Target> *>(p);
    MONITORINFO i{};
    i.cbSize = sizeof i;
    if (!GetMonitorInfoW(m, &i)) return TRUE;
    const RECT &r = i.rcMonitor;
    HDC screen = GetDC(nullptr);
    Capture::Target t{reinterpret_cast<quintptr>(m), false, {}, shrink(screen, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr)};
    ReleaseDC(nullptr, screen);
    t.name = T("Screen %1", "Tela %1").arg(l->size() + 1) + QString("  ·  %1 × %2").arg(r.right - r.left).arg(r.bottom - r.top);
    if (i.dwFlags & MONITORINFOF_PRIMARY) l->insert(l->begin(), t);
    else l->push_back(t);
    return TRUE;
}
static BOOL CALLBACK add_window(HWND w, LPARAM p)
{
    wchar_t name[200];
    DWORD pid = 0, hidden = 0;
    RECT r;
    LONG_PTR look = GetWindowLongPtrW(w, GWL_EXSTYLE);
    GetWindowThreadProcessId(w, &pid);
    if (!IsWindowVisible(w) || IsIconic(w) || pid == GetCurrentProcessId() || GetAncestor(w, GA_ROOT) != w || (look & WS_EX_TOOLWINDOW) || (GetWindow(w, GW_OWNER) && !(look & WS_EX_APPWINDOW))) return TRUE;
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &hidden, sizeof hidden)) && hidden) return TRUE;
    if (IsHungAppWindow(w) || !InternalGetWindowText(w, name, 200) || !*name || !GetWindowRect(w, &r) || r.right - r.left < 60 || r.bottom - r.top < 60) return TRUE;
    wchar_t kind[64] = L"";
    GetClassNameW(w, kind, 64);
    if (!wcscmp(kind, L"Progman") || !wcscmp(kind, L"WorkerW")) return TRUE; // the desktop itself
    HDC dc = GetDC(nullptr);
    reinterpret_cast<std::vector<Capture::Target> *>(p)->push_back({reinterpret_cast<quintptr>(w), true, QString::fromWCharArray(name), shrink(dc, 0, 0, r.right - r.left, r.bottom - r.top, w)});
    ReleaseDC(nullptr, dc);
    return TRUE;
}
std::vector<Capture::Target> Capture::targets()
{
    std::vector<Target> all;
    EnumDisplayMonitors(nullptr, nullptr, add_monitor, reinterpret_cast<LPARAM>(&all));
    for (size_t i = 0; i < all.size(); i++) all[i].name.replace(QRegularExpression("\\d+(?=  )"), QString::number(i + 1));
    EnumWindows(add_window, reinterpret_cast<LPARAM>(&all));
    return all;
}

// ---------------------------------------------------- used from far away
// This end of the helper for what belongs to the administrator.
class WinAdmin : public control::Admin {
public:
    // What it sees there. picture: the whole screen with the question of Windows,
    // only while desk is DESK_ASKS, and always then
    struct Sees { int desk = DESK_OPEN; RECT r{}; CURSORINFO pointer{}; const uint8_t *picture = nullptr; };
    using Show = std::function<void(const Sees &)>;
private:
    const control::Owner::Did did;
    const std::function<void()> over;
    std::mutex pressing, seeing;    // of orders; of the four below
    HANDLE orders, news;
    Show show;
    Sees now;
    int desk = DESK_OPEN;
    std::vector<uint8_t> rows;
    std::atomic<bool> ended{false};
    std::atomic<HANDLE> me{nullptr};
    std::thread ear;
    bool get(void *to, size_t n)
    {
        for (DWORD k = 0; n; to = static_cast<uint8_t *>(to) + k, n -= k) if (!ReadFile(news, to, DWORD(n), &k, nullptr) || !k) return false;
        return true;
    }
    void tell() // what came just now; seeing is locked
    {
        now.desk = desk == DESK_ASKS && rows.empty() ? int(DESK_OPEN) : desk; // it asks, but there is nothing to see yet
        now.picture = now.desk == DESK_ASKS ? rows.data() : nullptr;
        if (show) show(now);
    }
    void run()
    {
        const HANDLE h = OpenThread(SYNCHRONIZE | THREAD_TERMINATE, FALSE, GetCurrentThreadId());
        me = h ? h : INVALID_HANDLE_VALUE;
        for (admin_news n; get(&n, sizeof n);) {
            if (n.kind == ADMIN_TOUCHED) {
                if (did && !(n.a[0] && control::Puppet::their_alarm())) did(n.a[0]);
                continue;
            }
            std::lock_guard<std::mutex> g(seeing);
            if (n.kind == ADMIN_DESK) {
                if (n.a[0] != DESK_ASKS) rows = {};
                desk = n.a[0];
            } else if (n.kind == ADMIN_POINTER) {
                now.pointer.cbSize = sizeof now.pointer, now.pointer.ptScreenPos = {n.a[0], n.a[1]}, now.pointer.flags = DWORD(n.a[2]);
                now.pointer.hCursor = reinterpret_cast<HCURSOR>(intptr_t(n.a[3])); // the same number in every program of the session
            } else if (n.kind == ADMIN_PICTURE) {
                const RECT r{n.a[0], n.a[1], n.a[2], n.a[3]};
                const LONGLONG w = LONGLONG(r.right) - r.left, h = LONGLONG(r.bottom) - r.top;
                if (w < 16 || h < 16 || w > 16384 || h > 16384 || n.a[4] < 0 || n.a[5] < 1 || LONGLONG(n.a[4]) + n.a[5] > h) break;
                if (!EqualRect(&r, &now.r)) rows = {};
                now.r = r, rows.resize(size_t(w * h * 4));
                if (!get(&rows[size_t(n.a[4] * w * 4)], size_t(n.a[5] * w * 4))) break;
            } else break;
            tell();
        }
        { std::lock_guard<std::mutex> g(seeing); desk = DESK_OPEN, tell(); }
        if (!ended && over) over();
    }
public:
    WinAdmin(HANDLE to, HANDLE from, control::Owner::Did d, std::function<void()> f) : did(std::move(d)), over(std::move(f)), orders(to), news(from) { ear = std::thread([this] { run(); }); }
    ~WinAdmin() override { WinAdmin::end(); }
    void end() override
    {
        if (ended.exchange(true)) return;
        see({});
        { std::lock_guard<std::mutex> g(pressing); CloseHandle(orders), orders = nullptr; } // with this it goes away
        while (!me) Sleep(1);
        while (WaitForSingleObject(me, 50) == WAIT_TIMEOUT) CancelSynchronousIo(me);
        ear.join(), CloseHandle(me), CloseHandle(news);
    }
    void see(Show f) // from now on, and first what is there now; from its thread, or from this one
    {
        std::lock_guard<std::mutex> g(seeing);
        show = std::move(f), tell();
    }
    bool press(const INPUT &i) // false: it is gone
    {
        admin_order o{i.mi.dwFlags, i.mi.dx, i.mi.dy, i.mi.mouseData};
        if (i.type == INPUT_KEYBOARD) o = {i.ki.dwFlags | ADMIN_KEY, i.ki.wVk, i.ki.wScan, 0};
        DWORD k = 0;
        std::lock_guard<std::mutex> g(pressing);
        return orders && WriteFile(orders, &o, sizeof o, &k, nullptr) && k == sizeof o;
    }
};
std::shared_ptr<control::Admin> control::Admin::make(const std::string &two, Owner::Did did, std::function<void()> over)
{
    unsigned long long a = 0, b = 0;
    if (sscanf(two.c_str(), "%llu %llu", &a, &b) != 2 || !a || !b) return {};
    return std::make_shared<WinAdmin>(reinterpret_cast<HANDLE>(uintptr_t(a)), reinterpret_cast<HANDLE>(uintptr_t(b)), std::move(did), std::move(over));
}
// The mouse and the keyboard, as if they were plugged in here.
class WinHands : public control::Hands {
    std::mutex lock;
    RECT shown{};
    std::shared_ptr<WinAdmin> admin;
    void press(INPUT &i)
    {
        std::shared_ptr<WinAdmin> a;
        { std::lock_guard<std::mutex> g(lock); a = admin; }
        if (!a || !a->press(i)) SendInput(1, &i, sizeof i);
    }
    void mouse(DWORD what, LONG x, LONG y, DWORD data)
    {
        INPUT i{};
        i.type = INPUT_MOUSE, i.mi.dwFlags = what, i.mi.dx = x, i.mi.dy = y, i.mi.mouseData = data, i.mi.dwExtraInfo = control::Theirs;
        press(i);
    }
public:
    void with(std::shared_ptr<WinAdmin> a) { std::lock_guard<std::mutex> g(lock); admin.swap(a); }
    void over(const RECT &r) { std::lock_guard<std::mutex> g(lock); shown = r; }
    RECT over() { std::lock_guard<std::mutex> g(lock); return shown; }
    void at(double x, double y) override
    {
        const RECT r = over();
        const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN), w = qMax(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)), h = qMax(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        auto to = [](qint64 at, int all) { return LONG((at * 65536 + all - 1) / all); }; // of all the screens together; up, or it is the point before
        mouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK, to(r.left - left + std::lround(x * (r.right - r.left - 1)), w), to(r.top - top + std::lround(y * (r.bottom - r.top - 1)), h), 0);
    }
    void by(int dx, int dy) override { mouse(MOUSEEVENTF_MOVE, dx, dy, 0); }
    void button(int n, bool on) override
    {
        if (n < 2 && GetSystemMetrics(SM_SWAPBUTTON)) n ^= 1; // the friend means the first button of a hand, not the left one
        static const DWORD down[] = {MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_XDOWN, MOUSEEVENTF_XDOWN}, up[] = {MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP, MOUSEEVENTF_XUP, MOUSEEVENTF_XUP};
        mouse((on ? down : up)[n], 0, 0, n == 3 ? XBUTTON1 : n == 4 ? XBUTTON2 : 0);
    }
    void wheel(int dx, int dy) override
    {
        if (dy) mouse(MOUSEEVENTF_WHEEL, 0, 0, DWORD(-dy));
        if (dx) mouse(MOUSEEVENTF_HWHEEL, 0, 0, DWORD(dx));
    }
    void key(int code, bool on, bool) override // also one that is still held: Windows does not repeat what a program presses
    {
        INPUT i{};
        const int scan = control::scan_of(code);
        i.type = INPUT_KEYBOARD, i.ki.dwFlags = on ? 0 : KEYEVENTF_KEYUP, i.ki.dwExtraInfo = control::Theirs;
        // these two share a code, and only their names tell them apart
        if (code == control::PauseKey) i.ki.wVk = VK_PAUSE, i.ki.wScan = 0x45;
        else if (code == control::NumKey) i.ki.wVk = VK_NUMLOCK, i.ki.wScan = 0x45, i.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        else i.ki.wScan = WORD(scan & 0xff), i.ki.dwFlags |= KEYEVENTF_SCANCODE | (scan & 0x100 ? KEYEVENTF_EXTENDEDKEY : 0);
        press(i);
    }
};
// How the pointer looks. Drawn over black and over white: what differs lets
// through, and what is the other way around turns the colors below it, as the
// one for text does. Nobody can do that from far away: it gets a black line
// with a white border, which is seen over anything.
static QImage look_of(HCURSOR c, QPoint &hot)
{
    ICONINFO n{};
    BITMAP b{};
    if (!GetIconInfo(c, &n)) return {};
    GetObjectW(n.hbmColor ? n.hbmColor : n.hbmMask, sizeof b, &b);
    const int w = b.bmWidth, h = n.hbmColor ? b.bmHeight : b.bmHeight / 2;
    hot = QPoint(int(n.xHotspot), int(n.yHotspot));
    if (n.hbmColor) DeleteObject(n.hbmColor);
    if (n.hbmMask) DeleteObject(n.hbmMask);
    if (w < 1 || h < 1 || w > 256 || h > 256) return {};
    QImage over[2], r(w, h, QImage::Format_ARGB32);
    for (int k = 0; k < 2; k++) {
        BITMAPINFO i{};
        void *bits = nullptr;
        i.bmiHeader.biSize = sizeof i.bmiHeader, i.bmiHeader.biWidth = w, i.bmiHeader.biHeight = -h, i.bmiHeader.biPlanes = 1, i.bmiHeader.biBitCount = 32;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP map = CreateDIBSection(dc, &i, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (map && bits) {
            HGDIOBJ old = SelectObject(dc, map);
            memset(bits, k ? 0xff : 0, size_t(w) * size_t(h) * 4);
            DrawIconEx(dc, 0, 0, c, w, h, 0, nullptr, DI_NORMAL), GdiFlush();
            over[k] = QImage(static_cast<uchar *>(bits), w, h, w * 4, QImage::Format_RGB32).copy(), SelectObject(dc, old);
        }
        if (map) DeleteObject(map);
        DeleteDC(dc);
        if (over[k].isNull()) return {};
    }
    std::vector<QPoint> turned;
    bool any = false;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const QRgb on_black = over[0].pixel(x, y), on_white = over[1].pixel(x, y);
        const int lets = qGreen(on_white) - qGreen(on_black), a = qBound(0, 255 - lets, 255);
        auto color = [a](int v) { return a ? qMin(255, v * 255 / a) : 0; };
        if (lets < -40) turned.push_back({x, y}), r.setPixel(x, y, 0xff000000);
        else r.setPixel(x, y, a ? qRgba(color(qRed(on_black)), color(qGreen(on_black)), color(qBlue(on_black)), a) : 0);
        any |= a > 0;
    }
    for (QPoint t : turned) for (int y = -1; y < 2; y++) for (int x = -1; x < 2; x++)
        if (QPoint q = t + QPoint(x, y); r.valid(q) && !qAlpha(r.pixel(q))) r.setPixel(q, 0xffffffff);
    return any ? r : QImage();
}
struct Monitor {
    HMONITOR id;
    RECT r;
    std::wstring name;
    bool operator==(const Monitor &m) const { return id == m.id && EqualRect(&r, &m.r) && name == m.name; }
    static BOOL CALLBACK add(HMONITOR m, HDC, LPRECT, LPARAM p)
    {
        auto &to = *reinterpret_cast<std::vector<Monitor> *>(p);
        MONITORINFOEXW i{};
        i.cbSize = sizeof i;
        if (GetMonitorInfoW(m, &i)) to.insert(i.dwFlags & MONITORINFOF_PRIMARY ? to.begin() : to.end(), Monitor{m, i.rcMonitor, i.szDevice});
        return TRUE;
    }
    static std::vector<Monitor> all() // the main one first, as in the list for sharing
    {
        std::vector<Monitor> l;
        EnumDisplayMonitors(nullptr, nullptr, add, reinterpret_cast<LPARAM>(&l));
        return l;
    }
    static std::vector<Monitor> row() // as they stand, from left to right
    {
        std::vector<Monitor> l = all();
        std::sort(l.begin(), l.end(), [](const Monitor &a, const Monitor &b) { return a.r.left != b.r.left ? a.r.left < b.r.left : a.r.top < b.r.top; });
        return l;
    }
};
// Windows lets nobody press anything in a program that runs with more rights
// than the one who does it, such as the Task Manager.
static int rights(HANDLE process) // -1: not even that may be asked
{
    HANDLE t = nullptr;
    alignas(TOKEN_MANDATORY_LABEL) BYTE b[128];
    DWORD n = 0;
    int r = -1;
    if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return r;
    if (GetTokenInformation(t, TokenIntegrityLevel, b, sizeof b, &n)) {
        PSID s = reinterpret_cast<TOKEN_MANDATORY_LABEL *>(b)->Label.Sid;
        r = int(*GetSidSubAuthority(s, DWORD(*GetSidSubAuthorityCount(s) - 1)));
    }
    return CloseHandle(t), r;
}
static bool above_us(HWND w)
{
    static const int mine = rights(GetCurrentProcess());
    DWORD pid = 0;
    if (!w || !GetWindowThreadProcessId(w, &pid) || pid == GetCurrentProcessId()) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return GetLastError() == ERROR_ACCESS_DENIED;
    const int other = rights(p);
    return CloseHandle(p), other < 0 || other > mine;
}
static bool locked() // this PC, by the person. The first thing that Windows shows then is still on the usual desktop
{
    static auto ask = look_up<decltype(&WTSQuerySessionInformationW)>(L"wtsapi32.dll", "WTSQuerySessionInformationW");
    static auto done = look_up<decltype(&WTSFreeMemory)>(L"wtsapi32.dll", "WTSFreeMemory");
    LPWSTR b = nullptr;
    DWORD n = 0;
    if (!ask || !done || !ask(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &b, &n)) return false;
    const auto *x = reinterpret_cast<const WTSINFOEXW *>(b);
    const bool r = n >= sizeof *x && x->Level == 1 && x->Data.WTSInfoExLevel1.SessionFlags == 0 /* WTS_SESSIONSTATE_LOCK */;
    return done(b), r;
}

// ---------------------------------------------------------------- the picture
class WinCapture : public QObject, public Capture {
    Want want;
    std::thread work, eye;
    std::atomic<bool> stop{false}, apart{false};
    std::atomic<int> fps{30}, bars{Open};
    std::vector<Monitor> all;       // of a PC that is used from far away
    int at = 0;
    bool told = false;
    std::shared_ptr<WinHands> mine;
    std::shared_ptr<WinAdmin> helper;
    std::mutex gate;                // of what it sees: while Windows asks, the picture and the pointer come from there
    std::atomic<bool> helped{false};
    WinAdmin::Sees there;
    static std::wstring &last() { static std::wstring n; return n; } // the one that was shown, when another capture takes over
public:
    explicit WinCapture(bool away) { if (away) mine = std::make_shared<WinHands>(); }
    ~WinCapture() override { WinCapture::admin({}), end(); }
    void start(const Want &w) override
    {
        want = w, fps = w.fps;
        if (mine) {
            all = Monitor::row(), at = 0;
            for (size_t i = 0; i < all.size(); i++) if (!all[i].r.left && !all[i].r.top) at = int(i); // the main one
            for (size_t i = 0; w.again && i < all.size(); i++) if (all[i].name == last()) at = int(i);
            if (all.empty()) return tell([this] { if (failed) failed(T("This PC has no screen to show.", "Este PC não tem uma tela para mostrar.")); });
        }
        begin();
    }
    void speed(int n) override { fps = n; }
    std::shared_ptr<control::Hands> hands() override { return mine; }
    QList<QSize> screens() override { QList<QSize> l; for (const Monitor &m : all) l << QSize(m.r.right - m.r.left, m.r.bottom - m.r.top); return l; }
    int screen() override { return at; }
    void screen(int n) override
    {
        if (n < 0 || n >= int(all.size()) || n == at) return;
        end();
        { std::lock_guard<std::mutex> g(gate); at = n; }
        none_yet(), begin();
        if (helper) look();
    }
    int barred() override { return bars; }
    void admin(const std::shared_ptr<control::Admin> &a) override
    {
        if (!mine) return;
        if (helper) helper->see({});
        helper = std::static_pointer_cast<WinAdmin>(a), helped = bool(helper), mine->with(helper);
        if (helper) look();
        else sees({});
    }
private:
    void begin()
    {
        stop = false;
        if (mine) want.target = reinterpret_cast<quintptr>(all[size_t(at)].id), last() = all[size_t(at)].name, aim();
        work = std::thread([this] { run(); });
        if (mine) eye = std::thread([this] { watch(); });
    }
    void end()
    {
        stop = true;
        if (work.joinable()) work.join();
        if (eye.joinable()) eye.join();
    }
    void tell(std::function<void()> f) { QMetaObject::invokeMethod(this, std::move(f), Qt::QueuedConnection); }
    void look() { helper->see([this](const WinAdmin::Sees &s) { sees(s); }); }
    void sees(const WinAdmin::Sees &s)
    {
        { std::lock_guard<std::mutex> g(gate); there = s, there.picture = nullptr; if (s.picture) put(s.picture, int(s.r.right - s.r.left), int(s.r.bottom - s.r.top), int(s.r.right - s.r.left) * 4, false); }
        aim();
    }
    bool asks() const { return there.desk == DESK_ASKS; } // with that lock
    void aim() // the mouse goes where the picture is
    {
        std::lock_guard<std::mutex> g(gate);
        if (asks() || !all.empty()) mine->over(asks() ? there.r : all[size_t(at)].r);
    }
    // where the pointer is, how it looks, and what else changes there
    void watch()
    {
        HCURSOR was = nullptr;
        const RECT screen = all[size_t(at)].r;
        bool asked = false;
        int before = Open;
        UINT dpi = 96, same = 96;
        if (auto f = look_up<HRESULT(WINAPI *)(HMONITOR, int, UINT *, UINT *)>(L"shcore.dll", "GetDpiForMonitor")) f(all[size_t(at)].id, 0, &dpi, &same);
        const int size = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
        for (int turn = 0; !stop; turn++) {
            WinAdmin::Sees s;
            { std::lock_guard<std::mutex> g(gate); s = there; }
            const bool ask = s.desk == DESK_ASKS;
            const RECT r = ask ? s.r : screen;
            CURSORINFO c = s.pointer;
            c.cbSize = sizeof c;
            if (std::exchange(asked, ask) != ask) was = nullptr;
            const bool ok = ask ? c.hCursor || c.flags : GetCursorInfo(&c); // not while another desktop is in front
            if (ok) {
                QImage i;
                QPoint hot;
                if (c.hCursor && c.hCursor != was) {
                    was = c.hCursor, i = look_of(c.hCursor, hot);
                    if (i.width() == 32 && size > 32) hot = hot * size / 32, i = i.scaled(size, i.height() * size / 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation); // as Windows does on a screen with larger points
                }
                point([&](Pointer &p) {
                    p.apart = ask || apart, p.seen = c.flags & CURSOR_SHOWING && PtInRect(&r, c.ptScreenPos);
                    p.x = std::clamp(double(c.ptScreenPos.x - r.left) / qMax<LONG>(1, r.right - r.left - 1), 0., 1.), p.y = std::clamp(double(c.ptScreenPos.y - r.top) / qMax<LONG>(1, r.bottom - r.top - 1), 0., 1.);
                    if (!i.isNull()) p.image = i, p.hot = hot, p.shape++;
                });
            }
            if (turn % 40 == 20) {
                if (Monitor::row() != all) return tell([this] { if (stale) stale(); });
                const int now = locked() ? Locked : helped ? s.desk == DESK_SHUT ? Asks : Open : !ok ? Asks : above_us(GetForegroundWindow()) ? Above : Open;
                if ((now <= Above || now == before) && bars.exchange(now) != now) tell([this] { if (changed) changed(); }); // one desktop makes way for the other: that is no news yet
                before = now;
            }
            Sleep(8);
        }
    }
    void run()
    {
        Apartment a;
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IInspectable> shell;
        ComPtr<dx::Direct3D11::IDirect3DDevice> direct;
        ComPtr<cap::IGraphicsCaptureItem> item;
        ComPtr<cap::IDirect3D11CaptureFramePool> pool;
        ComPtr<cap::IGraphicsCaptureSession> session;
        auto d3d = look_up<decltype(&D3D11CreateDevice)>(L"d3d11.dll", "D3D11CreateDevice");
        auto wrap = look_up<HRESULT(WINAPI *)(IDXGIDevice *, IInspectable **)>(L"d3d11.dll", "CreateDirect3D11DeviceFromDXGIDevice");
        auto items = FACTORY(IGraphicsCaptureItemInterop, ItemName);
        auto pools = FACTORY(cap::IDirect3D11CaptureFramePoolStatics2, PoolName);
        HRESULT r = d3d && wrap && items && pools ? S_OK : E_NOTIMPL;
        if (SUCCEEDED(r) && FAILED(r = d3d(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
            r = d3d(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
        if (SUCCEEDED(r)) r = device.As(&dxgi);
        if (SUCCEEDED(r)) r = wrap(dxgi.Get(), &shell);
        if (SUCCEEDED(r)) r = shell.As(&direct);
        HWND window = want.window ? reinterpret_cast<HWND>(want.target) : nullptr;
        if (SUCCEEDED(r)) r = window ? items->CreateForWindow(window, __uuidof(cap::IGraphicsCaptureItem), reinterpret_cast<void **>(item.GetAddressOf()))
                                     : items->CreateForMonitor(reinterpret_cast<HMONITOR>(want.target), __uuidof(cap::IGraphicsCaptureItem), reinterpret_cast<void **>(item.GetAddressOf()));
        ABI::Windows::Graphics::SizeInt32 size{};
        if (SUCCEEDED(r)) r = item->get_Size(&size);
        size.Width = qMax<INT32>(size.Width, 1), size.Height = qMax<INT32>(size.Height, 1);
        const auto format = dx::DirectXPixelFormat_B8G8R8A8UIntNormalized;
        if (SUCCEEDED(r)) r = pools->CreateFreeThreaded(direct.Get(), format, 2, size, &pool);
        if (SUCCEEDED(r)) r = pool->CreateCaptureSession(item.Get(), &session);
        ComPtr<CaptureInterval> five;
        int rate = fps;
        auto often = [&] { if (five) five->put_MinUpdateInterval(qMax(10000, 5000000 / rate)); }; // half of the time between two pictures, so that none is missed
        if (SUCCEEDED(r)) {
            ComPtr<cap::IGraphicsCaptureSession3> three; // Windows 11 can leave the yellow border out
            if (SUCCEEDED(session.As(&three))) three->put_IsBorderRequired(FALSE);
            ComPtr<cap::IGraphicsCaptureSession2> two; // Windows 10 2004 can leave the pointer out: then it goes apart
            if (mine) apart = SUCCEEDED(session.As(&two)) && SUCCEEDED(two->put_IsCursorCaptureEnabled(FALSE));
            session.Get()->QueryInterface(CaptureIntervalId, reinterpret_cast<void **>(five.GetAddressOf())), often();
            r = session->StartCapture();
        }
        if (FAILED(r)) {
            QString why = T("Windows did not let Elo capture this (%1).", "O Windows não deixou o Elo capturar isto (%1).").arg(quint32(r), 8, 16, QChar('0'));
            return tell([this, why] { if (failed) failed(why); });
        }
        tell([this] { if (!std::exchange(told, true) && ready) ready(want.window); }); // another screen is no news
        ComPtr<ID3D11Texture2D> copy;
        D3D11_TEXTURE2D_DESC have{};
        qint64 gap = 1000000 / rate;
        QElapsedTimer clock;
        clock.start();
        qint64 due = 0;
        int cw = 0, ch = 0;         // of what is in the copy
        bool away = false;          // the picture comes from the helper
        auto show = [&] {
            D3D11_MAPPED_SUBRESOURCE m;
            if (!copy || FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return;
            std::lock_guard<std::mutex> g(gate); // else this one could take the place of the question
            if (!(away = asks())) put(static_cast<uint8_t *>(m.pData), cw, ch, int(m.RowPitch), false);
            context->Unmap(copy.Get(), 0);
        };
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        timeBegin();
        while (!stop) {
            if (rate != fps) rate = fps, gap = 1000000 / rate, due = 0, often();
            qint64 now = clock.nsecsElapsed() / 1000;
            if (now < due) { Sleep(DWORD(std::clamp<qint64>((due - now) / 1000, 1, 15))); continue; }
            if (window ? !IsWindow(window) : !GetMonitorInfoW(reinterpret_cast<HMONITOR>(want.target), &mi)) {
                tell([this] { if (mine ? stale : over) (mine ? stale : over)(); });
                break;
            }
            ComPtr<cap::IDirect3D11CaptureFrame> frame, next;
            while (SUCCEEDED(pool->TryGetNextFrame(&next)) && next) shut(frame.Get()), frame = next, next.Reset(); // the newest one
            if (!frame) { // nothing new yet: look again soon, or a picture would wait for a whole turn
                if (bool ask = [this] { std::lock_guard<std::mutex> g(gate); return asks(); }(); ask != away) away = ask, away ? void() : show(); // the question is over
                Sleep(rate > 60 ? 1 : 4);
                continue;
            }
            due = qMax(due + gap, now - gap);
            ComPtr<dx::Direct3D11::IDirect3DSurface> surface;
            ComPtr<DxgiAccess> access;
            ComPtr<ID3D11Texture2D> texture;
            ABI::Windows::Graphics::SizeInt32 is{};
            if (SUCCEEDED(frame->get_ContentSize(&is)) && SUCCEEDED(frame->get_Surface(&surface)) &&
                SUCCEEDED(surface.Get()->QueryInterface(DxgiAccessId, reinterpret_cast<void **>(access.GetAddressOf()))) &&
                SUCCEEDED(access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void **>(texture.GetAddressOf())))) {
                D3D11_TEXTURE2D_DESC t;
                texture->GetDesc(&t);
                if (!copy || t.Width != have.Width || t.Height != have.Height) {
                    have = t;
                    have.Usage = D3D11_USAGE_STAGING, have.BindFlags = 0, have.CPUAccessFlags = D3D11_CPU_ACCESS_READ, have.MiscFlags = 0, have.MipLevels = have.ArraySize = 1;
                    copy.Reset();
                    if (FAILED(device->CreateTexture2D(&have, nullptr, &copy))) copy.Reset();
                }
                cw = int(qMin<UINT>(t.Width, UINT(qMax<INT32>(is.Width, 0)))), ch = int(qMin<UINT>(t.Height, UINT(qMax<INT32>(is.Height, 0))));
                if (copy) context->CopyResource(copy.Get(), texture.Get()), show();
            }
            shut(frame.Get());
            if (is.Width > 0 && is.Height > 0 && (is.Width != size.Width || is.Height != size.Height)) { // the window has another size now
                size = is;
                pool->Recreate(direct.Get(), format, 2, size);
            }
        }
        timeEnd();
        shut(session.Get()), shut(pool.Get());
    }
    static void shut(IUnknown *u)
    {
        ComPtr<ABI::Windows::Foundation::IClosable> c;
        if (u && SUCCEEDED(u->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable), reinterpret_cast<void **>(c.GetAddressOf())))) c->Close();
    }
    // Sleep in steps of a millisecond instead of 16, only meanwhile. Windows 11
    // forgets that, and slows a program down, when its windows are behind a
    // game or minimized, which is how one shares a game.
    static void timeBegin() { if (auto f = look_up<UINT(WINAPI *)(UINT)>(L"winmm.dll", "timeBeginPeriod")) f(1); awake(true); }
    static void timeEnd() { if (auto f = look_up<UINT(WINAPI *)(UINT)>(L"winmm.dll", "timeEndPeriod")) f(1); awake(false); }
    static void awake(bool on)
    {
        struct { ULONG version, control, state; } s{1, on ? 5u : 0u, 0}; // PROCESS_POWER_THROTTLING_STATE: execution speed 1, timer resolution 4
        auto f = look_up<BOOL(WINAPI *)(HANDLE, int, LPVOID, DWORD)>(L"kernel32.dll", "SetProcessInformation");
        if (f && !f(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &s, sizeof s) && on) s.control = 1, f(GetCurrentProcess(), 4, &s, sizeof s); // Windows 10 only knows the first
    }
};
Capture *Capture::make(bool away) { return new WinCapture(away); }
QString Capture::asks() { return {}; } // only Elo asks here
bool Capture::chosen(bool) { return false; }

// ------------------------------------------------------------------ the sound
class WinHearing : public Hearing {
    std::unique_ptr<ScreenSound> listener; // the last one, so that it stops before the rest goes
public:
    bool hear(const QString &what, quintptr window, QString *why) override
    {
        if (what.isEmpty()) return listener.reset(), true;
        unsigned long tree = what == Window ? ScreenSound::owner(reinterpret_cast<void *>(window)) : 0;
        auto l = listener ? nullptr : std::make_unique<ScreenSound>();
        if (l) l->raw = [this](const int16_t *pcm, unsigned n) { out(pcm, n); };
        if ((l ? l : listener)->listen(what.toStdString(), tree)) {
            if (l) listener = std::move(l);
            return true;
        }
        if (why) *why = what == NoTalk ? T("Leaving out the talk apps needs Windows 10 version 2004 or later. Choose another sound.", "Deixar de fora os apps de conversa precisa do Windows 10 versão 2004 ou mais novo. Escolha outra opção de som.")
                      : what == All ? T("Windows did not let Elo hear what this PC plays.", "O Windows não deixou o Elo ouvir o que este PC toca.")
                                    : T("The sound of only one program needs Windows 10 version 2004 or later. Choose another sound.", "O som de só um programa precisa do Windows 10 versão 2004 ou mais novo. Escolha outra opção de som.");
        return false;
    }
};
Hearing *Hearing::make() { return new WinHearing; }
std::vector<Hearing::Program> Hearing::programs()
{
    std::vector<Program> l;
    for (const auto &p : ScreenSound::players()) l.push_back({QString::fromStdString(p.key), QString::fromStdString(p.name)});
    return l;
}
