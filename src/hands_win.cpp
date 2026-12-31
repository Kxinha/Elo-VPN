// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Using a PC from far away, the part of Windows that is not in capture_win.cpp:
// all the keys of this PC for the one of the friend while its picture has the
// keyboard, the mouse without an edge for a game, and the controllers. Those in
// the hand are read with XInput, and the ones of a PlayStation from their HID
// device. The one of a friend is made by the driver ViGEmBus, as Windows has no
// other way for it: Elo offers to install it, see PadHelp in remote_ui.h. And
// whoever sits at this PC while a friend uses it, whom raw input tells apart.
#include "control.h"
#include <QWindow>
#include <cwctype>
#include <map>
#include <string>
#include <thread>
#include <windows.h>
#include <winioctl.h>
#include <xinput.h>
using namespace control;

// older versions of Windows, and those without the part for media, lack some of it
template <class F> static F look_up(const wchar_t *dll, const char *name)
{
    HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    FARPROC p = m ? GetProcAddress(m, name) : nullptr;
    F f = nullptr;
    static_assert(sizeof f == sizeof p, "a function");
    memcpy(&f, &p, sizeof p);
    return f;
}
struct Event { // that stays set until somebody resets it
    HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Event() = default;
    Event(const Event &) = delete;
    ~Event() { CloseHandle(h); }
};

// While this PC is used by one friend, whoever sits at it may use the PC of
// another one. Windows gives the raw input of the mouse to one window of a
// program, and does not call the hook for the keys while the same program has
// the raw input of the keyboard. So the grip has both for that time, and
// WinOwner hears from it.
enum { Mice = WM_APP + 1, Board, Touched, Alarm }; // the first two: the grip took it, or let go of it
static std::atomic<HWND> sitting{nullptr};      // the window of WinOwner, while there is one
static std::atomic<bool> has_mice{false}, has_board{false}; // the grip
static void grips(std::atomic<bool> &what, UINT is, bool on)
{
    what = on;
    if (HWND w = sitting) SendMessageTimeoutW(w, is, 0, 0, SMTO_NORMAL, 200, nullptr); // it is over when this is
}
static void to_owner(UINT what, ULONG_PTR by)
{
    static std::atomic<ULONGLONG> last{0};
    const HWND w = sitting;
    const ULONGLONG t = GetTickCount64();
    if (!w || by == Theirs || (what == Touched && t - last < 50)) return;
    last = t, PostMessageW(w, what, 0, 0);
}

// -------------------------------------------------- the keyboard and the mouse
class WinGrip : public Grip {
    enum { Keys_ = WM_APP + 1, NoKeys, Raw, NoRaw };
    const HWND window;
    std::thread work;
    DWORD id = 0;
    std::atomic<bool> held{false};
    bool down[KeysMost] = {};       // only touched by the thread
    int last_x = -1, last_y = -1;   // of a mouse that says where it is, as in a virtual machine
    RECT cage{};
    static std::atomic<WinGrip *> &now() { static std::atomic<WinGrip *> g{nullptr}; return g; } // the hook has no other way to know; only one window has the keyboard

    static LRESULT CALLBACK key(int what, WPARAM w, LPARAM l)
    {
        WinGrip *g = now();
        if (what == HC_ACTION && g && GetForegroundWindow() == g->window && g->took(*reinterpret_cast<KBDLLHOOKSTRUCT *>(l))) return 1;
        return CallNextHookEx(nullptr, what, w, l);
    }
    bool took(const KBDLLHOOKSTRUCT &k)
    {
        const bool on = !(k.flags & LLKHF_UP);
        int scan = int(k.scanCode);
        if (!scan) scan = int(MapVirtualKeyW(k.vkCode, MAPVK_VK_TO_VSC)); // pressed by a program that did not say it
        if (scan > 0xff) return true; // the Ctrl that Windows makes up beside AltGr
        const int code = key_of_windows(unsigned(scan) | (k.flags & LLKHF_EXTENDED ? 0x100 : 0));
        const bool ctrl = down[29] || down[97], more = down[42] || down[54] || down[56] || down[100] || down[125] || down[126];
        if (sitting && on && code == AlarmKey && ctrl && !more && k.dwExtraInfo != Theirs) return to_owner(Alarm, 0), true; // the friend who uses this PC is meant
        to_owner(Touched, k.dwExtraInfo);
        if (!down[code] && (!on || GetAsyncKeyState(int(k.vkCode)) & 0x8000)) return false; // it went down before all this: Windows also has to know that it comes up
        const bool again = on && down[code];
        down[code] = on;
        if (code && pressed) pressed(code, k.vkCode >= 'A' && k.vkCode <= 'Z' ? char(k.vkCode) : 0, on, again);
        return true;
    }
    static LRESULT CALLBACK ear(HWND w, UINT m, WPARAM a, LPARAM b)
    {
        if (m == WM_INPUT) if (WinGrip *g = now()) g->raw(reinterpret_cast<HRAWINPUT>(b));
        return DefWindowProcW(w, m, a, b);
    }
    void raw(HRAWINPUT h)
    {
        RAWINPUT r;
        UINT n = sizeof r;
        if (GetRawInputData(h, RID_INPUT, &r, &n, sizeof r.header) == UINT(-1) || r.header.dwType != RIM_TYPEMOUSE) return;
        const RAWMOUSE &m = r.data.mouse;
        to_owner(Touched, m.ulExtraInformation);
        if (!held || GetForegroundWindow() != window) return;
        int dx = int(m.lLastX), dy = int(m.lLastY);
        if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {
            const bool all = m.usFlags & MOUSE_VIRTUAL_DESKTOP;
            const int x = MulDiv(int(m.lLastX), GetSystemMetrics(all ? SM_CXVIRTUALSCREEN : SM_CXSCREEN), 65535), y = MulDiv(int(m.lLastY), GetSystemMetrics(all ? SM_CYVIRTUALSCREEN : SM_CYSCREEN), 65535);
            dx = last_x < 0 ? 0 : x - last_x, dy = last_x < 0 ? 0 : y - last_y, last_x = x, last_y = y;
        }
        if ((dx || dy) && moved) moved(dx, dy);
        RECT c; // Windows opens the cage whenever another window shows up
        if (GetClipCursor(&c) && !EqualRect(&c, &cage)) ClipCursor(&cage);
    }
    void run()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // each key of this PC waits for it
        WNDCLASSW c{};
        c.lpfnWndProc = ear, c.hInstance = GetModuleHandleW(nullptr), c.lpszClassName = L"EloGrip";
        RegisterClassW(&c);
        HWND w = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
        HHOOK hook = nullptr;
        auto mice = [w](bool on) {
            RAWINPUTDEVICE d{1, 2, DWORD(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? w : nullptr};
            if (on) grips(has_mice, Mice, true);
            RegisterRawInputDevices(&d, 1, sizeof d);
            if (!on) grips(has_mice, Mice, false);
        };
        for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) {
            if (m.hwnd) { DispatchMessageW(&m); continue; }
            if (m.message == Keys_ && !hook) memset(down, 0, sizeof down), grips(has_board, Board, true), hook = SetWindowsHookExW(WH_KEYBOARD_LL, key, c.hInstance, 0);
            if (m.message == NoKeys && hook) UnhookWindowsHookEx(hook), hook = nullptr, grips(has_board, Board, false);
            if (m.message == Raw) last_x = -1, mice(true);
            if (m.message == NoRaw) mice(false);
        }
        if (hook) UnhookWindowsHookEx(hook), grips(has_board, Board, false);
        if (w) DestroyWindow(w);
    }
    void say(UINT m) { PostThreadMessageW(id, m, 0, 0); }
public:
    explicit WinGrip(QWindow *w) : window(reinterpret_cast<HWND>(w->winId()))
    {
        Event ready;
        work = std::thread([this, &ready] {
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE), id = GetCurrentThreadId(), SetEvent(ready.h); // now it has a queue
            run();
        });
        WaitForSingleObject(ready.h, INFINITE);
    }
    ~WinGrip() override
    {
        WinGrip::keys(false), WinGrip::lock(false), say(WM_QUIT), work.join();
        WinGrip *me = this;
        now().compare_exchange_strong(me, nullptr);
    }
    void keys(bool on) override
    {
        if (on) now() = this;
        say(on ? UINT(Keys_) : UINT(NoKeys));
    }
    bool lock(bool on) override
    {
        if (on == held.exchange(on)) return true;
        POINT p{};
        GetCursorPos(&p), cage = {p.x, p.y, p.x + 1, p.y + 1};
        if (on) now() = this;
        return ClipCursor(on ? &cage : nullptr), say(on ? UINT(Raw) : UINT(NoRaw)), true;
    }
};
Grip *Grip::make(QWindow *w) { return new WinGrip(w); }

// -------------------------------------------------------- whoever sits at this PC
// Raw input tells of each mouse, touchpad, finger, pen and key, whatever is in
// front. What the friend does comes along, and carries Theirs. Over a window of
// the administrator it says nothing, and there the friend cannot do anything
// either. The key that throws the friend out works there too: Windows keeps it
// for who asks for it, and does not let the others see it go down.
class WinOwner : public Owner {
    enum { Rest = 1, Held, Again, Every = 100 };  // the timers; ms between two that are told
    const Did did;
    std::thread work;
    DWORD id = 0;
    std::atomic<bool> ready{false};
    // only of the thread
    HWND ear = nullptr;
    std::map<int, UINT> down;       // the keys and the buttons that are held, by the number of Linux, with their names here
    ULONGLONG told = 0, from = 0, at = 0; // when that was told; since when these movements are added up; when one of those changed
    LONGLONG dx = 0, dy = 0;
    LONG last_x = -100000, last_y = -100000; // of a mouse that says where it is, as in a virtual machine
    bool waits = false, mice = false, board = false; // the last two: what it hears by itself

    static void listen(USHORT page, USHORT what, HWND w) // null: not any more
    {
        RAWINPUTDEVICE d{page, what, DWORD(w ? RIDEV_INPUTSINK : RIDEV_REMOVE), w};
        RegisterRawInputDevices(&d, 1, sizeof d);
    }
    void touched()
    {
        const ULONGLONG t = GetTickCount64();
        if (t - told >= Every) return told = t, std::exchange(waits, false) ? void(KillTimer(ear, Rest)) : void(), did(false);
        if (!std::exchange(waits, true)) SetTimer(ear, Rest, UINT(Every - (t - told)), nullptr);
    }
    void alarm() { if (!Puppet::their_alarm()) did(true); }
    void press(int code, UINT name, bool on)
    {
        if (on) down[code] = name;
        else down.erase(code);
        at = GetTickCount64();
        down.empty() ? KillTimer(ear, Held) : SetTimer(ear, Held, 400, nullptr);
        touched();
    }
    bool any(int a, int b) const { return down.count(a) || down.count(b); }
    void heard(HRAWINPUT h)
    {
        RAWINPUT r;
        UINT n = sizeof r;
        if (GetRawInputData(h, RID_HEADER, &r, &n, sizeof r.header) == UINT(-1)) return;
        if (r.header.dwType == RIM_TYPEHID) return touched(); // a finger or a pen
        n = sizeof r;
        if (GetRawInputData(h, RID_INPUT, &r, &n, sizeof r.header) == UINT(-1)) return;
        if (r.header.dwType == RIM_TYPEKEYBOARD) {
            const RAWKEYBOARD &k = r.data.keyboard;
            const bool on = !(k.Flags & RI_KEY_BREAK);
            const int code = k.Flags & RI_KEY_E1 ? int(PauseKey) : key_of_windows(k.MakeCode | (k.Flags & RI_KEY_E0 ? 0x100u : 0));
            if (k.ExtraInformation == Theirs || k.VKey == 0xff /* only a part of one */) return;
            // that it came up is all that is seen of it when another program has asked for the same keys
            if (!on && code == AlarmKey && any(29, 97) && !any(42, 54) && !any(56, 100) && !any(125, 126)) did(true);
            return code ? press(code, k.VKey, on) : touched();
        }
        const RAWMOUSE &m = r.data.mouse;
        if (m.ulExtraInformation == Theirs) return;
        static const struct { USHORT on, off; UINT name; } five[] = {{RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP, VK_LBUTTON}, {RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP, VK_RBUTTON}, {RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, VK_MBUTTON}, {RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP, VK_XBUTTON1}, {RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP, VK_XBUTTON2}};
        for (auto &b : five) if (m.usButtonFlags & (b.on | b.off)) press(-int(b.name), b.name, m.usButtonFlags & b.on);
        if (m.usButtonFlags & (RI_MOUSE_WHEEL | 0x800 /* the other wheel */)) touched();
        if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {
            if (std::abs(m.lLastX - last_x) + std::abs(m.lLastY - last_y) > 200) last_x = m.lLastX, last_y = m.lLastY, touched();
            return;
        }
        // a desk that shakes moves a mouse too, a hair to one side and back
        const ULONGLONG t = GetTickCount64();
        if (t - from > 200) from = t, dx = dy = 0;
        dx += m.lLastX, dy += m.lLastY;
        if (std::llabs(dx) + std::llabs(dy) >= 10) from = 0, touched();
    }
    void tick(WPARAM which)
    {
        if (which == Again && ask()) KillTimer(ear, Again);
        if (which == Rest) KillTimer(ear, Rest), waits = false, touched();
        if (which != Held) return;
        // what came up while a window of the administrator was in front was not heard
        for (auto i = down.begin(); i != down.end();) i = GetAsyncKeyState(int(i->second)) & 0x8000 ? std::next(i) : down.erase(i);
        if (down.empty() || GetTickCount64() - at > 60000) KillTimer(ear, Held); // one that is stuck is nobody
        else touched();
    }
    bool ask() { return RegisterHotKey(ear, 1, MOD_CONTROL | MOD_NOREPEAT, VK_F3); }
    static LRESULT CALLBACK hear(HWND w, UINT m, WPARAM a, LPARAM b)
    {
        auto *me = reinterpret_cast<WinOwner *>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (me && m == WM_INPUT) me->heard(reinterpret_cast<HRAWINPUT>(b));
        if (me && m == WM_TIMER) me->tick(a);
        if (me && m == WM_HOTKEY) me->alarm();
        if (me && (m == Mice || m == Board)) me->own();
        if (me && m == Touched) me->touched();
        if (me && m == Alarm) me->did(true);
        return DefWindowProcW(w, m, a, b);
    }
    void own() // what the grip has not
    {
        if (mice == has_mice) mice = !has_mice, listen(1, 2, mice ? ear : nullptr);
        if (board == has_board) board = !has_board, listen(1, 6, board ? ear : nullptr);
        if (!board) down.clear();
    }
    void run()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // it does little, and a game may use all of this PC
        WNDCLASSW c{};
        c.lpfnWndProc = hear, c.hInstance = GetModuleHandleW(nullptr), c.lpszClassName = L"EloOwner";
        RegisterClassW(&c);
        if (!(ear = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr))) return;
        SetWindowLongPtrW(ear, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this)), sitting = ear;
        static constexpr USHORT others[] = {4, 2, 5}; // a finger, a pen, a touchpad
        for (USHORT o : others) listen(13, o, ear);
        own();
        if (!ask()) SetTimer(ear, Again, 5000, nullptr); // another program has it now
        ready = true;
        for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) DispatchMessageW(&m);
        sitting = nullptr;
        if (mice) listen(1, 2, nullptr);
        if (board) listen(1, 6, nullptr);
        for (USHORT o : others) listen(13, o, nullptr);
        UnregisterHotKey(ear, 1), DestroyWindow(ear);
    }
public:
    explicit WinOwner(Did f) : did(std::move(f))
    {
        Event queue;
        work = std::thread([this, &queue] {
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE), id = GetCurrentThreadId(), SetEvent(queue.h);
            run();
        });
        WaitForSingleObject(queue.h, INFINITE);
    }
    ~WinOwner() override { PostThreadMessageW(id, WM_QUIT, 0, 0), work.join(); }
    bool sees() const override { return ready; }
};
Owner *Owner::make(Did did) { return new WinOwner(std::move(did)); }
bool Owner::possible() { return true; }

// ---------------------------------------------------------------- the controllers
// the devices that offer something, by the number of that offer
static std::vector<std::wstring> devices(GUID what)
{
    using Size = ULONG(WINAPI *)(PULONG, LPGUID, const wchar_t *, ULONG);
    using List = ULONG(WINAPI *)(LPGUID, const wchar_t *, wchar_t *, ULONG, ULONG);
    static auto size = look_up<Size>(L"cfgmgr32.dll", "CM_Get_Device_Interface_List_SizeW");
    static auto list = look_up<List>(L"cfgmgr32.dll", "CM_Get_Device_Interface_ListW");
    std::vector<std::wstring> r;
    ULONG n = 0;
    if (!size || !list || size(&n, &what, nullptr, 0) || n < 2) return r;
    std::vector<wchar_t> b(n + 64);
    if (!list(&what, nullptr, b.data(), ULONG(b.size()), 0)) for (const wchar_t *p = b.data(); *p; p += wcslen(p) + 1) r.push_back(p);
    return r;
}
// XInput has four places
struct Seen { DWORD turn; XINPUT_GAMEPAD pad; DWORD more; }; // more: only the function without a name writes there
static bool seen(int place, Seen &s)
{
    using Get = DWORD(WINAPI *)(DWORD, Seen *);
    static const Get get = [] { auto f = look_up<Get>(L"xinput1_4.dll", MAKEINTRESOURCEA(100)); return f ? f : look_up<Get>(L"xinput1_4.dll", "XInputGetState"); }(); // the first also knows the button in the middle
    return get && !get(DWORD(place), &s);
}
static unsigned taken() { unsigned r = 0; Seen s; for (int i = 0; i < XUSER_MAX_COUNT; i++) if (seen(i, s)) r |= 1u << i; return r; }
static std::atomic<unsigned> theirs{0}; // those with the controller of a friend: it does not go back to the friend
static std::atomic<int> coming{0};      // and as many that do not have a place yet

namespace vigem { // how the driver is spoken to, see BusShared.h of ViGEmClient
static const GUID Bus = {0x96E42B22, 0xF5E9, 0x42F8, {0xB0, 0x43, 0xED, 0x0F, 0x93, 0x2F, 0x01, 0x4F}};
constexpr DWORD code(DWORD n, DWORD rights) { return CTL_CODE(0x2a /* a bus */, 0x801 + n, METHOD_BUFFERED, rights); }
enum : DWORD { Plug = code(0, FILE_WRITE_DATA), Unplug = code(1, FILE_WRITE_DATA), Version = code(2, FILE_WRITE_DATA), Ready = code(3, FILE_WRITE_DATA),
               Shakes = code(0x200, FILE_READ_DATA | FILE_WRITE_DATA), Report = code(0x201, FILE_WRITE_DATA) };
struct Head { ULONG size, serial; };
struct New { Head h; ULONG kind; USHORT vendor, product; };
struct State { Head h; XINPUT_GAMEPAD pad; };
struct Shake { Head h; UCHAR strong, weak, light; };
static_assert(sizeof(New) == 16 && sizeof(State) == 20 && sizeof(Shake) == 12, "as the driver has them");
// waits for the answer, but not for ever
static bool ask(HANDLE bus, DWORD what, void *b, DWORD n, DWORD ms = 2000)
{
    Event e;
    OVERLAPPED o{};
    DWORD got = 0;
    const bool answers = what >> 14 & FILE_READ_DATA;
    o.hEvent = e.h;
    if (DeviceIoControl(bus, what, b, n, answers ? b : nullptr, answers ? n : 0, &got, &o)) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    if (WaitForSingleObject(e.h, ms) != WAIT_OBJECT_0) CancelIoEx(bus, &o);
    return GetOverlappedResult(bus, &o, &got, TRUE);
}
static HANDLE open()
{
    for (const std::wstring &p : devices(Bus)) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        Head v{sizeof v, 1};
        if (ask(h, Version, &v, sizeof v)) return h;
        CloseHandle(h);
    }
    return nullptr;
}
}
// The ones of the friend: controllers of an Xbox 360, which every game knows.
class WinPadsOut : public PadsOut {
    const PadsOut::Shake shake;
    HANDLE bus;
    std::mutex lock;
    PadState wants[PadsMost];       // with the lock
    std::atomic<bool> stop{false};
    HANDLE bell = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread work;
    struct One {
        PadState is;
        ULONG serial = 0;
        int place = -1;             // of XInput. The driver has a question for it, and forgets to give the answer
        unsigned before = 0;        // the places that were taken without it
        ULONGLONG until = 0;        // it is looked for; the first one ever takes Windows a while
        Event done;
        OVERLAPPED o{};
        vigem::Shake says{};
        bool listens = false;
    };
    void listen(One &p)
    {
        p.o = {}, p.o.hEvent = p.done.h, ResetEvent(p.done.h), p.says = {{sizeof p.says, p.serial}, 0, 0, 0};
        p.listens = DeviceIoControl(bus, vigem::Shakes, &p.says, sizeof p.says, &p.says, sizeof p.says, nullptr, &p.o) || GetLastError() == ERROR_IO_PENDING;
    }
    void placed(One &p, int at) // -1: it has none
    {
        if (p.until) p.until = 0, coming--;
        if (at >= 0 && at != p.place) {
            if (p.place >= 0) theirs &= ~(1u << p.place);
            p.place = at, theirs |= 1u << at;
        }
    }
    void plug(One &p)
    {
        coming++, p.until = GetTickCount64() + 20000, p.before = taken();
        for (ULONG s = 1; s <= 128 && !p.serial; s++) { // other programs may have some too
            vigem::New n{{sizeof n, s}, 0, 0x045e, 0x028e};
            if (vigem::ask(bus, vigem::Plug, &n, sizeof n)) p.serial = s;
        }
        if (!p.serial) return placed(p, -1);
        vigem::Head h{sizeof h, p.serial};
        vigem::ask(bus, vigem::Ready, &h, sizeof h, 5000), p.is = {}, p.is.on = true, listen(p);
    }
    void unplug(int n, One &p)
    {
        DWORD got;
        vigem::Head h{sizeof h, p.serial};
        if (p.listens) CancelIoEx(bus, &p.o);
        vigem::ask(bus, vigem::Unplug, &h, sizeof h);
        if (std::exchange(p.listens, false)) GetOverlappedResult(bus, &p.o, &got, TRUE); // the driver writes into it until then
        placed(p, -1);
        if (p.place >= 0) theirs &= ~(1u << p.place);
        p.serial = 0, p.place = -1, p.is = {};
        if (shake) shake(n, 0, 0);
    }
    void run()
    {
        One all[PadsMost];
        while (!stop) {
            HANDLE e[PadsMost + 1] = {bell};
            int who[PadsMost + 1] = {-1};
            DWORD n = 1, wait = INFINITE;
            for (int i = 0; i < PadsMost; i++) {
                One &p = all[i];
                PadState w;
                { std::lock_guard<std::mutex> g(lock); w = wants[i]; }
                if (w.on && !p.serial) plug(p);
                if (!w.on && p.serial) unplug(i, p);
                if (!p.serial) continue;
                if (p.is != w) {
                    vigem::State s{{sizeof s, p.serial}, {w.buttons, w.lt, w.rt, w.lx, w.ly, w.rx, w.ry}};
                    if (vigem::ask(bus, vigem::Report, &s, sizeof s)) p.is = w;
                    else wait = 20; // not quite there yet
                }
                if (p.until) { // the one that was not there before
                    const unsigned now = taken() & ~p.before & ~theirs;
                    int at = 0;
                    while (at < 4 && !(now >> at & 1)) at++;
                    if (at < 4 || GetTickCount64() > p.until) placed(p, at < 4 ? at : -1);
                    else wait = std::min<DWORD>(wait, 30);
                }
                if (p.listens) who[n] = i, e[n++] = p.done.h;
            }
            const DWORD r = WaitForMultipleObjects(n, e, FALSE, wait) - WAIT_OBJECT_0;
            if (!r || r >= n) continue;
            One &p = all[who[r]];
            DWORD got;
            const bool ok = GetOverlappedResult(bus, &p.o, &got, FALSE);
            const uint8_t strong = p.says.strong, weak = p.says.weak, light = p.says.light;
            p.listens = false;
            if (!ok) continue;
            if (light < 4) placed(p, light); // the one that Windows lit
            listen(p);
            if (shake) shake(who[r], strong, weak);
        }
        for (int i = 0; i < PadsMost; i++) if (all[i].serial) unplug(i, all[i]);
    }
public:
    WinPadsOut(Shake f, HANDLE b) : shake(std::move(f)), bus(b) { work = std::thread([this] { run(); }); }
    ~WinPadsOut() override
    {
        stop = true, SetEvent(bell), work.join();
        CloseHandle(bell), CloseHandle(bus);
    }
    bool set(int n, const PadState &p) override // a new one takes a moment, and the mouse does not wait for it
    {
        { std::lock_guard<std::mutex> g(lock); wants[n] = p; }
        return SetEvent(bell), true;
    }
};
PadsOut *PadsOut::make(Shake shake)
{
    HANDLE b = vigem::open();
    return b ? new WinPadsOut(std::move(shake), b) : nullptr;
}
bool PadsOut::possible()
{
    HANDLE b = vigem::open();
    if (b) CloseHandle(b);
    return b;
}

// What a controller of a PlayStation says, with a cable or over Bluetooth:
// there it says less until some program asks for more, and both are read.
static bool of_sony(PadState &p, const uint8_t *b, size_t n, bool five, bool air)
{
    const bool new_ = five && (b[0] == 0x31 || !air);
    const size_t at = b[0] == 1 ? 1 : five && b[0] == 0x31 ? 2 : !five && b[0] == 0x11 ? 3 : 0;
    if (!at || n < at + (new_ ? 10 : 9)) return false;
    const uint8_t *s = b + at, *k = s + (new_ ? 7 : 4);
    static const uint16_t cross[] = {PadState::Up, PadState::Up | PadState::Right, PadState::Right, PadState::Right | PadState::Down, PadState::Down, PadState::Down | PadState::Left, PadState::Left, PadState::Left | PadState::Up};
    static const struct { int byte, bit; uint16_t is; } keys[] = {{0, 0x10, PadState::X}, {0, 0x20, PadState::A}, {0, 0x40, PadState::B}, {0, 0x80, PadState::Y}, {1, 1, PadState::LB}, {1, 2, PadState::RB},
        {1, 0x10, PadState::Back}, {1, 0x20, PadState::Start}, {1, 0x40, PadState::LS}, {1, 0x80, PadState::RS}, {2, 1, PadState::Guide}};
    auto stick = [](int v) { v = v * 2 - 255; return int16_t(std::abs(v) < 4 ? 0 : v * 32767 / 255); };
    p.on = true, p.buttons = (k[0] & 15) < 8 ? cross[k[0] & 15] : uint16_t(0);
    for (auto &x : keys) if (k[x.byte] & x.bit) p.buttons |= x.is;
    p.lt = s[new_ ? 4 : 7], p.rt = s[new_ ? 5 : 8];
    p.lx = stick(s[0]), p.ly = stick(255 - s[1]), p.rx = stick(s[2]), p.ry = stick(255 - s[3]);
    return true;
}
// and how it is told to rumble; returns how long that is
static size_t to_sony(uint8_t *b, bool five, bool air, uint8_t strong, uint8_t weak)
{
    memset(b, 0, 78);
    if (five) {
        uint8_t *c = b + (air ? 3 : 1);
        b[0] = air ? 0x31 : 0x02, c[0] = 3 /* as the older ones did it */, c[2] = weak, c[3] = strong;
        if (air) b[2] = 0x10;
    } else {
        uint8_t *c = b + (air ? 3 : 1);
        b[0] = air ? 0x11 : 0x05, c[0] = 1, c[3] = weak, c[4] = strong;
        if (air) b[1] = 0xc0;
    }
    if (!air) return five ? 48 : 32;
    uint32_t crc = ~0u;
    auto add = [&crc](uint8_t v) { crc ^= v; for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0); };
    add(0xa2);
    for (int i = 0; i < 74; i++) add(b[i]);
    crc = ~crc;
    for (int i = 0; i < 4; i++) b[74 + i] = uint8_t(crc >> 8 * i);
    return 78;
}

// The real ones.
class WinPadsIn : public PadsIn {
    using Set = DWORD(WINAPI *)(DWORD, XINPUT_VIBRATION *);
    const News news;
    const Set shakes = look_up<Set>(L"xinput1_4.dll", "XInputSetState");
    struct One {
        int place = -1;             // of XInput
        HANDLE hid = nullptr;       // or this one
        std::wstring path;
        bool five = false, air = false;
        std::vector<uint8_t> b;
        size_t out = 0;             // how long all that goes to it has to be
        OVERLAPPED o{};
        std::unique_ptr<Event> done;
        PadState is, said;
        uint8_t strong = 0, weak = 0;
        bool is_on() const { return place >= 0 || hid; }
    };
    One all[PadsMost];
    std::mutex lock;
    std::atomic<bool> stop{false};
    HANDLE bell = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread work;
    static PadState of(const XINPUT_GAMEPAD &g)
    {
        PadState p;
        p.on = true, p.buttons = uint16_t(g.wButtons & 0xf7ff), p.lt = g.bLeftTrigger, p.rt = g.bRightTrigger, p.lx = g.sThumbLX, p.ly = g.sThumbLY, p.rx = g.sThumbRX, p.ry = g.sThumbRY;
        return p;
    }
    One *free_one() { for (One &o : all) if (!o.is_on()) return &o; return nullptr; }
    static bool read(One &o)
    {
        o.o = {}, o.o.hEvent = o.done->h, ResetEvent(o.done->h);
        return ReadFile(o.hid, o.b.data(), DWORD(o.b.size()), nullptr, &o.o) || GetLastError() == ERROR_IO_PENDING;
    }
    static void forget(One &o)
    {
        DWORD got;
        if (o.hid) CancelIoEx(o.hid, &o.o), GetOverlappedResult(o.hid, &o.o, &got, TRUE), CloseHandle(o.hid);
        PadState was = o.said;
        o = One(), o.said = was; // that it is gone is news too
    }
    void search()
    {
        for (int i = 0; i < XUSER_MAX_COUNT; i++) {
            Seen s{};
            One *mine = nullptr;
            for (One &o : all) if (o.place == i) mine = &o;
            if (theirs >> i & 1) { if (mine) forget(*mine); continue; }
            if (One *o = mine || coming || !seen(i, s) ? nullptr : free_one()) o->place = i, o->is = of(s.pad);
        }
        static const GUID hid = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
        struct Attributes { ULONG size; USHORT vendor, product, version; };
        struct Caps { USHORT usage, page, in, out, rest[28]; }; // HIDP_CAPS, whose end is of no use here
        static auto who = look_up<BOOLEAN(WINAPI *)(HANDLE, Attributes *)>(L"hid.dll", "HidD_GetAttributes");
        static auto open = look_up<BOOLEAN(WINAPI *)(HANDLE, void **)>(L"hid.dll", "HidD_GetPreparsedData");
        static auto shut = look_up<BOOLEAN(WINAPI *)(void *)>(L"hid.dll", "HidD_FreePreparsedData");
        static auto caps = look_up<LONG(WINAPI *)(void *, Caps *)>(L"hid.dll", "HidP_GetCaps");
        if (!who || !open || !shut || !caps) return;
        for (const std::wstring &p : devices(hid)) {
            std::wstring low = p;
            for (wchar_t &c : low) c = wchar_t(towlower(c));
            bool have = low.find(L"054c") == std::wstring::npos;
            for (One &o : all) have |= o.path == p;
            One *o = have ? nullptr : free_one();
            if (!o) continue;
            HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            Attributes a{sizeof a, 0, 0, 0};
            Caps c{};
            void *d = nullptr;
            const bool five = who(h, &a) && (a.product == 0x0ce6 || a.product == 0x0df2), four = a.product == 0x05c4 || a.product == 0x09cc || a.product == 0x0ba0;
            const bool ok = a.vendor == 0x054c && (five || four) && open(h, &d) && caps(d, &c) >= 0 && c.page == 1 && c.usage == 5 && c.in >= 10;
            if (d) shut(d);
            if (!ok) { CloseHandle(h); continue; }
            o->hid = h, o->path = p, o->five = five, o->air = c.in != 64, o->b.resize(c.in), o->out = c.out, o->done = std::make_unique<Event>(), o->is = {}, o->is.on = true;
            if (!read(*o)) forget(*o);
        }
    }
    void run()
    {
        auto finer = look_up<UINT(WINAPI *)(UINT)>(L"winmm.dll", "timeBeginPeriod"), back = look_up<UINT(WINAPI *)(UINT)>(L"winmm.dll", "timeEndPeriod");
        bool fine = false;
        for (ULONGLONG next = 0; !stop;) {
            std::vector<std::pair<int, PadState>> say;
            HANDLE e[PadsMost + 1] = {bell};
            int who[PadsMost + 1] = {-1};
            DWORD n = 1;
            bool x = false;
            {
                std::lock_guard<std::mutex> g(lock);
                if (GetTickCount64() >= next) search(), next = GetTickCount64() + 1500;
                for (int i = 0; i < PadsMost; i++) {
                    One &o = all[i];
                    Seen s{};
                    if (o.place >= 0) { if (theirs >> o.place & 1 || !seen(o.place, s)) forget(o); else o.is = of(s.pad), x = true; }
                    if (o.is != o.said) o.said = o.is, say.push_back({i, o.is});
                    if (o.hid) who[n] = i, e[n++] = o.done->h;
                }
            }
            for (auto &s : say) if (news) news(s.first, s.second);
            if (x != fine && finer && back) (x ? finer : back)(1), fine = x; // else 4 ms are 16
            const DWORD r = WaitForMultipleObjects(n, e, FALSE, x ? 4 : 400) - WAIT_OBJECT_0;
            if (!r || r >= n) continue;
            std::lock_guard<std::mutex> g(lock);
            One &o = all[who[r]];
            DWORD got = 0;
            if (!o.hid || !GetOverlappedResult(o.hid, &o.o, &got, FALSE)) { forget(o); continue; } // unplugged
            of_sony(o.is, o.b.data(), got, o.five, o.air);
            if (!read(o)) forget(o);
        }
        if (fine) back(1);
    }
    void quiet(One &o) // or as it should be now
    {
        if (o.place >= 0 && shakes) {
            XINPUT_VIBRATION v{WORD(o.strong * 257), WORD(o.weak * 257)};
            shakes(DWORD(o.place), &v);
        } else if (o.hid) {
            std::vector<uint8_t> b(std::max<size_t>(78, o.out));
            Event e;
            OVERLAPPED w{};
            DWORD got, k = DWORD(std::max(to_sony(b.data(), o.five, o.air, o.strong, o.weak), o.out));
            w.hEvent = e.h;
            if (!WriteFile(o.hid, b.data(), k, nullptr, &w) && GetLastError() == ERROR_IO_PENDING && WaitForSingleObject(e.h, 100) != WAIT_OBJECT_0) CancelIoEx(o.hid, &w);
            GetOverlappedResult(o.hid, &w, &got, TRUE);
        }
    }
public:
    explicit WinPadsIn(News f) : news(std::move(f)) { work = std::thread([this] { run(); }); }
    ~WinPadsIn() override
    {
        stop = true, SetEvent(bell), work.join();
        for (One &o : all) if (o.is_on()) { if (o.strong || o.weak) o.strong = o.weak = 0, quiet(o); forget(o); }
        CloseHandle(bell);
    }
    void shake(int n, uint8_t strong, uint8_t weak) override
    {
        if (n < 0 || n >= PadsMost) return;
        std::lock_guard<std::mutex> g(lock);
        One &o = all[n];
        if (!o.is_on() || (o.strong == strong && o.weak == weak)) return;
        o.strong = strong, o.weak = weak, quiet(o);
    }
};
PadsIn *PadsIn::make(News news) { return new WinPadsIn(std::move(news)); }
