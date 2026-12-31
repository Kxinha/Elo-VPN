// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Using a PC from far away, the part of Linux that is not in the portal of
// capture_linux.cpp: a mouse and a keyboard where the desktop has no such
// portal, the pointer held in its place, the controllers, and whoever sits here.
#include "capture.h"
#include "wayland.h"
#include <QGuiApplication>
#include <QRectF>
#include <QWindow>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <map>
#include <string>
#include <thread>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
using namespace control;

static int64_t ms_now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
// the globals of a compositor, by name, and the screens, of which there are many
struct Globals : std::map<std::string, std::pair<uint32_t, uint32_t>> { std::vector<std::pair<uint32_t, uint32_t>> outputs; };
static Globals globals(wl_proxy *display, wl_event_queue *q, wl_proxy *&registry)
{
    auto &l = way::Lib::get();
    Globals all;
    wl_proxy *d = l.wrap(display);
    if (!d) return all;
    l.set_queue(d, q);
    registry = way::make(d, 1, l.registry, 1, way::U(0));
    l.unwrap(d);
    if (!registry) return all;
    static thread_local Globals *into; // later ones are only of interest to who asks for them
    static const way::Heard news = [](uint32_t what, const wl_argument *a) {
        if (what || !into) return;
        into->emplace(a[1].s, std::make_pair(a[0].u, a[2].u));
        if (!strcmp(a[1].s, "wl_output")) into->outputs.push_back({a[0].u, a[2].u});
    };
    into = &all;
    l.listen(registry, way::heard, &news, nullptr);
    l.roundtrip(display, q), into = nullptr;
    return all;
}
template <class M> static wl_proxy *take(wl_proxy *registry, const M &all, const wl_interface *kind, uint32_t most)
{
    auto g = all.find(kind->name);
    if (g == all.end()) return nullptr;
    uint32_t v = std::min(g->second.second, most);
    return way::make(registry, 0, kind, v, way::U(g->second.first), way::S(kind->name), way::U(v), way::U(0));
}

// ------------------------------------------- the desktops without such a portal
// Those of wlroots (labwc, Sway, Hyprland, Xplora DE) let a program bring a mouse
// and a keyboard of its own. The keyboard has the layout of the person, so that
// each key does there what is written on it.
class WaylandHands : public Hands {
    way::Lib &l = way::Lib::get();
    wl_proxy *display = nullptr, *registry = nullptr, *seat = nullptr, *mice = nullptr, *boards = nullptr, *mouse = nullptr, *board = nullptr, *real = nullptr;
    wl_event_queue *q = nullptr;
    std::function<QRectF()> which;
    std::mutex lock;
    way::Heard layout;
    uint32_t mods = 0, locks = 0;
    bool typed = false;
    static uint32_t stamp() { return uint32_t(ms_now()); }
    void out() { l.flush(display), l.pending(display, q); }
    // A PC without a keyboard has no layout to copy, and Sway says so. It gets the usual one of the system.
    bool usual()
    {
        void *lib = dlopen("libxkbcommon.so.0", RTLD_NOW);
        auto call = [lib](const char *n) { return lib ? dlsym(lib, n) : nullptr; };
        const auto begin = reinterpret_cast<void *(*)(int)>(call("xkb_context_new"));
        const auto build = reinterpret_cast<void *(*)(void *, const void *, int)>(call("xkb_keymap_new_from_names"));
        const auto words = reinterpret_cast<char *(*)(void *, int)>(call("xkb_keymap_get_as_string"));
        const auto drop_map = reinterpret_cast<void (*)(void *)>(call("xkb_keymap_unref")), drop = reinterpret_cast<void (*)(void *)>(call("xkb_context_unref"));
        if (!begin || !build || !words || !drop_map || !drop) return false;
        void *all = begin(0), *map = all ? build(all, nullptr, 0) : nullptr;
        char *text = map ? words(map, 1) : nullptr;
        const size_t n = text ? strlen(text) + 1 : 0;
        const int fd = n ? memfd_create("elo-keys", MFD_CLOEXEC) : -1;
        const bool good = fd >= 0 && write(fd, text, n) == ssize_t(n);
        if (good) way::send(board, 0, way::U(1), way::H(fd), way::U(uint32_t(n)));
        if (fd >= 0) ::close(fd);
        if (map) drop_map(map);
        if (all) drop(all);
        return free(text), good;
    }
public:
    bool ok = false;
    explicit WaylandHands(std::function<QRectF()> w) : which(std::move(w)) // the part of all the screens together that is shown
    {
        if (!l.ok || !(display = l.connect(nullptr)) || !(q = l.queue(display))) return;
        auto &k = way::Kinds::get();
        auto all = globals(display, q, registry);
        if (!registry) return;
        seat = take(registry, all, l.seat, 1), mice = take(registry, all, &k.mice, 2), boards = take(registry, all, &k.boards, 1);
        if (!seat || !mice || !boards) return;
        mouse = way::make(mice, 0, &k.mouse, 1, way::O(seat), way::U(0)), board = way::make(boards, 0, &k.board, 1, way::O(seat), way::U(0));
        real = way::make(seat, 1, l.keyboard, 1, way::U(0)); // to learn its layout
        layout = [this](uint32_t what, const wl_argument *a) {
            if (what) return; // only the layout
            if (a[0].u == 1 && !typed) way::send(board, 0, way::U(1), way::H(a[1].h), way::U(a[2].u)), typed = true;
            ::close(a[1].h);
        };
        if (real) l.listen(real, way::heard, &layout, nullptr);
        l.roundtrip(display, q), l.roundtrip(display, q);
        if (board && !typed) typed = usual(), l.roundtrip(display, q);
        ok = mouse && board && typed && !l.error(display);
    }
    ~WaylandHands() override
    {
        if (!display) return;
        way::end(mouse, 8), way::end(board, 3);
        for (wl_proxy *p : {real, mice, boards, seat, registry}) if (p) l.destroy(p);
        l.flush(display);
        if (q) l.no_queue(q);
        l.disconnect(display);
    }
    void at(double x, double y) override
    {
        const QRectF r = which();
        const uint32_t all = 10000000;
        auto point = [&](double from, double size, double k) { return way::U(uint32_t(std::clamp(from + size * k, 0., 1.) * (all - 1))); };
        std::lock_guard<std::mutex> g(lock);
        way::send(mouse, 1, way::U(stamp()), point(r.x(), r.width(), x), point(r.y(), r.height(), y), way::U(all), way::U(all)), way::send(mouse, 4), out();
    }
    void by(int dx, int dy) override { std::lock_guard<std::mutex> g(lock); way::send(mouse, 0, way::U(stamp()), way::F(dx), way::F(dy)), way::send(mouse, 4), out(); }
    void button(int n, bool on) override { std::lock_guard<std::mutex> g(lock); way::send(mouse, 2, way::U(stamp()), way::U(uint32_t(BTN_LEFT + n)), way::U(on)), way::send(mouse, 4), out(); }
    void wheel(int dx, int dy) override
    {
        std::lock_guard<std::mutex> g(lock);
        int part[2] = {dy, dx};
        way::send(mouse, 5, way::U(0));
        for (uint32_t axis = 0; axis < 2; axis++) if (part[axis]) {
            if (part[axis] % 120) way::send(mouse, 3, way::U(stamp()), way::U(axis), way::F(part[axis] / 8.));
            else way::send(mouse, 7, way::U(stamp()), way::U(axis), way::F(part[axis] / 8.), way::I(part[axis] / 120));
        }
        way::send(mouse, 4), out();
    }
    void key(int code, bool on, bool again) override
    {
        if (again) return;
        std::lock_guard<std::mutex> g(lock);
        way::send(board, 1, way::U(stamp()), way::U(uint32_t(code)), way::U(on));
        // the bits that every layout of XKB has at the same places
        static const std::map<int, uint32_t> bit = {{KEY_LEFTSHIFT, 1}, {KEY_RIGHTSHIFT, 1}, {KEY_LEFTCTRL, 4}, {KEY_RIGHTCTRL, 4}, {KEY_LEFTALT, 8}, {KEY_LEFTMETA, 64}, {KEY_RIGHTMETA, 64}, {KEY_RIGHTALT, 128}};
        auto b = bit.find(code);
        if (b != bit.end()) mods = on ? mods | b->second : mods & ~b->second;
        else if (on && code == KEY_CAPSLOCK) locks ^= 2;
        else if (on && code == KEY_NUMLOCK) locks ^= 16;
        else return out();
        way::send(board, 2, way::U(mods), way::U(0), way::U(locks), way::U(0)), out();
    }
};
// And the picture straight from the desktop, without a portal in the middle: it
// would ask each time, and it does not say which screen it shows.
class WaylandCapture : public QObject, public Capture {
    struct Screen { uint32_t name = 0; wl_proxy *p = nullptr, *place = nullptr; int w = 0, h = 0, turn = 0; QRect at; way::Heard news, moved; };
    way::Lib &l = way::Lib::get();
    wl_proxy *display = nullptr, *registry = nullptr, *later = nullptr, *manager = nullptr, *shm = nullptr, *places = nullptr, *shot = nullptr, *pool = nullptr, *buffer = nullptr;
    wl_event_queue *q = nullptr;
    std::vector<std::unique_ptr<Screen>> all;
    QList<QSize> shapes; // of them, as they were at the start
    way::Heard plugs, tells;
    std::shared_ptr<WaylandHands> moves;
    std::thread work;
    std::atomic<bool> stop{false};
    std::atomic<int> rate{30}, now{0};
    std::mutex where; // of at, of every screen
    QRectF part()
    {
        std::lock_guard<std::mutex> g(where);
        QRect u, me = all[size_t(now)]->at;
        for (auto &s : all) u |= s->at;
        return u.isEmpty() || me.isEmpty() ? QRectF(0, 0, 1, 1) : QRectF(double(me.x() - u.x()) / u.width(), double(me.y() - u.y()) / u.height(), double(me.width()) / u.width(), double(me.height()) / u.height());
    }
    int bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK), shown = -1;
    uint32_t version = 1;
    // of the picture that is being made
    uint8_t *memory = nullptr;
    size_t size = 0;
    uint32_t format = 0, w = 0, h = 0, stride = 0;
    bool upside = false, whole = false, bad = false, lost = false, first = true;
    void free_buffer()
    {
        way::end(buffer, 0), way::end(pool, 1);
        if (memory) munmap(memory, size);
        memory = nullptr, size = 0;
    }
    bool take_buffer(uint32_t f, uint32_t a, uint32_t b, uint32_t s)
    {
        if (memory && f == format && a == w && b == h && s == stride) return true;
        free_buffer(), format = f, w = a, h = b, stride = s;
        if (!w || !h || w > 32768 || h > 32768 || stride < w * 4) return false;
        size = size_t(stride) * h;
        int fd = memfd_create("elo-screen", MFD_CLOEXEC);
        if (fd < 0 || ftruncate(fd, off_t(size)) || size > INT32_MAX) return fd >= 0 && ::close(fd), size = 0, false;
        void *m = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED) {
            memory = static_cast<uint8_t *>(m), pool = way::make(shm, 0, l.pool, 1, way::U(0), way::H(fd), way::I(int32_t(size)));
            buffer = way::make(pool, 0, l.buffer, 1, way::U(0), way::I(0), way::I(int32_t(w)), way::I(int32_t(h)), way::I(int32_t(stride)), way::U(format));
        }
        return ::close(fd), buffer;
    }
    // the next one that is different; of a screen that was not shown until now, as it is
    void copy() { if (buffer && !bad) way::send(shot, version >= 2 && !first ? 2 : 0, way::O(buffer)); else bad = true; }
    void ask()
    {
        const Screen &s = *all[size_t(shown)];
        whole = bad = upside = false;
        shot = way::make(manager, 0, &way::Kinds::get().shot, version, way::U(0), way::I(0), way::O(s.p));
        l.listen(shot, way::heard, &tells, nullptr);
    }
    void run()
    {
        int64_t due = 0;
        while (!stop && !l.error(display) && !lost) {
            if (shown != now) way::end(shot, 1), shown = now, due = 0, first = true;
            int64_t t = ms_now();
            if (!shot && t >= due) ask();
            l.flush(display);
            pollfd p[2] = {{l.get_fd(display), POLLIN, 0}, {bell, POLLIN, 0}};
            eventfd_t n;
            if (poll(p, 2, shot ? 1000 : int(std::max<int64_t>(1, due - t))) > 0) {
                if (p[1].revents) eventfd_read(bell, &n);
                if (p[0].revents && l.dispatch(display, q) < 0) break;
            }
            if (whole) {
                const Screen &s = *all[size_t(shown)];
                const bool rgb = format == 0x34324258 || format == 0x34324241; // XB24, AB24
                if (upside) put(memory + size_t(stride) * (h - 1), int(w), int(h), -int(stride), rgb, s.turn);
                else put(memory, int(w), int(h), int(stride), rgb, s.turn);
                due = std::max(due + 1000 / rate, ms_now() - 2), first = false;
            }
            if (bad) due = ms_now() + 200;
            if (whole || bad) way::end(shot, 1), whole = bad = false;
        }
        way::end(shot, 1), free_buffer(), l.flush(display);
        if (!stop) QMetaObject::invokeMethod(this, [this] { if (lost && stale) stale(); else if (over) over(); }, Qt::QueuedConnection);
    }
public:
    bool ok = false;
    WaylandCapture()
    {
        if (!l.ok || !(display = l.connect(nullptr)) || !(q = l.queue(display))) return;
        auto &k = way::Kinds::get();
        auto have = globals(display, q, registry);
        if (!registry || !have.count(k.shots.name) || !have.count(k.mice.name) || !have.count(k.boards.name) || !have.count(k.places.name)) return;
        version = std::min(3u, have[k.shots.name].second), manager = ::take(registry, have, &k.shots, 3), shm = ::take(registry, have, l.shm, 1), places = ::take(registry, have, &k.places, 3);
        moves = std::make_shared<WaylandHands>([this] { return part(); });
        ok = manager && shm && places && moves->ok;
        if (ok) for (auto &g : have.outputs) {
            auto s = std::make_unique<Screen>();
            Screen *me = s.get();
            me->name = g.first, me->p = way::make(registry, 0, l.output, std::min(4u, g.second), way::U(g.first), way::S("wl_output"), way::U(std::min(4u, g.second)), way::U(0));
            me->news = [me](uint32_t what, const wl_argument *a) {
                if (what == 0) me->turn = a[7].i & 3;
                else if (what == 1 && a[0].u & 1) me->w = a[1].i, me->h = a[2].i;
            };
            me->moved = [this, me](uint32_t what, const wl_argument *a) {
                std::lock_guard<std::mutex> lk(where);
                if (what == 0) me->at.moveTo(a[0].i, a[1].i);
                else if (what == 1) me->at.setSize({a[0].i, a[1].i});
            };
            l.listen(me->p, way::heard, &me->news, nullptr);
            me->place = way::make(places, 1, &k.place, std::min(3u, have[k.places.name].second), way::U(0), way::O(me->p)), l.listen(me->place, way::heard, &me->moved, nullptr);
            all.push_back(std::move(s));
        }
        l.roundtrip(display, q);
        std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a->at.x() != b->at.x() ? a->at.x() < b->at.x() : a->at.y() < b->at.y(); });
        for (auto &s : all) {
            if (s->at.topLeft().isNull()) now = int(shapes.size());
            shapes << (s->turn & 1 ? QSize(s->h, s->w) : QSize(s->w, s->h));
        }
        ok = ok && !all.empty();
        tells = [this](uint32_t what, const wl_argument *a) {
            if (what == 0) { // more than one kind may come: the first that is not strange
                const uint32_t f = a[0].u;
                if ((f > 1 && f != 0x34324258 && f != 0x34324241) || bad) return;
                if (!take_buffer(f, a[1].u, a[2].u, a[3].u)) bad = true;
                else if (version < 3) copy();
            } else if (what == 1) upside = a[0].u & 1;
            else if (what == 2) whole = true;
            else if (what == 3) bad = true;
            else if (what == 6) copy();
        };
        plugs = [this](uint32_t what, const wl_argument *a) { // a screen came or went
            const bool mine = std::any_of(all.begin(), all.end(), [&](const auto &s) { return s->name == a[0].u; });
            if (what ? mine : !mine && !strcmp(a[1].s, "wl_output")) lost = true;
        };
        if (wl_proxy *d = l.wrap(display)) { // one that hears what comes later
            l.set_queue(d, q), later = way::make(d, 1, l.registry, 1, way::U(0)), l.unwrap(d);
            l.listen(later, way::heard, &plugs, nullptr);
        }
    }
    ~WaylandCapture() override
    {
        stop = true, eventfd_write(bell, 1);
        if (work.joinable()) work.join();
        moves.reset();
        if (display) {
            for (auto &s : all) way::end(s->place, 0), l.destroy(s->p);
            for (wl_proxy *p : {manager, shm, places, later, registry}) if (p) l.destroy(p);
            if (q) l.no_queue(q);
            l.disconnect(display);
        }
        ::close(bell);
    }
    void start(const Want &want) override
    {
        rate = want.fps;
        for (size_t i = 0; want.again && i < all.size(); i++) if (all[i]->name == last()) now = int(i);
        last() = all[size_t(now)]->name;
        point([](Pointer &p) { p.apart = true; }); // it is left out of the picture; how it looks is not told
        if (!want.settle) work = std::thread([this] { run(); });
        QMetaObject::invokeMethod(this, [this] { if (ready) ready(false); }, Qt::QueuedConnection);
    }
    void speed(int fps) override { rate = fps; }
    std::shared_ptr<Hands> hands() override { return moves; }
    QList<QSize> screens() override { return shapes; }
    int screen() override { return now; }
    void screen(int n) override { if (n >= 0 && n < int(all.size()) && n != now) now = n, last() = all[size_t(n)]->name, eventfd_write(bell, 1), none_yet(); }
    static uint32_t &last() { static uint32_t n; return n; } // the one that was seen, when another capture takes over
};
Capture *wayland_capture() // null where the desktop does not have it
{
    auto c = std::make_unique<WaylandCapture>();
    return c->ok ? c.release() : nullptr;
}

// ---------------------------------------------------------------- on this side
// What Qt has of the system, by the names that it always had. The class is the
// one of Qt; it is only called through its table, so nothing of the private
// parts of Qt is needed to build, nor one version of it to run.
class QPlatformNativeInterface : public QObject {
public:
    virtual void *nativeResourceForIntegration(const QByteArray &) = 0;
    virtual void *nativeResourceForContext(const QByteArray &, void *) = 0;
    virtual void *nativeResourceForScreen(const QByteArray &, void *) = 0;
    virtual void *nativeResourceForWindow(const QByteArray &, QWindow *) = 0;
};
class LinuxGrip : public Grip {
    way::Lib &l = way::Lib::get();
    QWindow *window;
    wl_proxy *display = nullptr, *registry = nullptr, *seat = nullptr, *pointer = nullptr, *locks = nullptr, *relatives = nullptr, *inhibits = nullptr;
    wl_proxy *locked = nullptr, *relative = nullptr, *inhibitor = nullptr;
    wl_event_queue *q = nullptr;
    way::Heard motion;
    bool x11 = QGuiApplication::platformName() == "xcb";
    wl_proxy *surface() { return static_cast<wl_proxy *>(QGuiApplication::platformNativeInterface()->nativeResourceForWindow("surface", window)); }
public:
    explicit LinuxGrip(QWindow *w) : window(w)
    {
        auto *native = QGuiApplication::platformNativeInterface();
        if (!QGuiApplication::platformName().startsWith("wayland") || !native || !l.ok) return;
        display = static_cast<wl_proxy *>(native->nativeResourceForIntegration("wl_display"));
        if (!display || !(q = l.queue(display))) return;
        auto &k = way::Kinds::get();
        auto all = globals(display, q, registry);
        if (!registry) return;
        seat = take(registry, all, l.seat, 1), locks = take(registry, all, &k.locks, 1), relatives = take(registry, all, &k.relatives, 1), inhibits = take(registry, all, &k.inhibits, 1);
        for (wl_proxy *p : {seat, locks, relatives, inhibits}) if (p) l.set_queue(p, nullptr); // what they bring comes with the events of Qt
        if (seat) pointer = way::make(seat, 0, l.pointer, 1, way::U(0));
        motion = [this](uint32_t, const wl_argument *a) { if (moved) moved(a[4].f / 256., a[5].f / 256.); }; // as the hand moved it, without acceleration
    }
    ~LinuxGrip() override
    {
        LinuxGrip::keys(false), LinuxGrip::lock(false);
        if (!display) return;
        way::end(locks, 0), way::end(relatives, 0), way::end(inhibits, 0);
        for (wl_proxy *p : {pointer, seat, registry}) if (p) l.destroy(p);
        if (q) l.no_queue(q);
    }
    void keys(bool on) override
    {
        if (x11) return void(window->setKeyboardGrabEnabled(on));
        if (!on) way::end(inhibitor, 0);
        else if (wl_proxy *s = inhibits && !inhibitor ? surface() : nullptr) inhibitor = way::make(inhibits, 1, &way::Kinds::get().inhibitor, 1, way::U(0), way::O(s), way::O(seat));
        if (display) l.flush(display);
    }
    bool lock(bool on) override
    {
        if (!on) {
            way::end(relative, 0), way::end(locked, 0);
            if (display) l.flush(display);
            return true;
        }
        if (!locks || !relatives || !pointer) return false;
        if (locked) return true;
        wl_proxy *s = surface();
        auto &k = way::Kinds::get();
        if (!s || !(relative = way::make(relatives, 1, &k.relative, 1, way::U(0), way::O(pointer)))) return false;
        l.listen(relative, way::heard, &motion, nullptr);
        locked = way::make(locks, 1, &k.locked, 1, way::U(0), way::O(s), way::O(pointer), way::O(nullptr), way::U(2 /* again each time it comes back */));
        l.flush(display);
        return locked;
    }
};
Grip *Grip::make(QWindow *w) { return new LinuxGrip(w); }

// ---------------------------------------------------------------- the controllers
static const struct { uint16_t bit, code; } pad_keys[] = {{PadState::A, BTN_SOUTH}, {PadState::B, BTN_EAST}, {PadState::X, 0x133}, {PadState::Y, 0x134}, {PadState::LB, BTN_TL}, {PadState::RB, BTN_TR},
    {PadState::Back, BTN_SELECT}, {PadState::Start, BTN_START}, {PadState::Guide, BTN_MODE}, {PadState::LS, BTN_THUMBL}, {PadState::RS, BTN_THUMBR}};
static constexpr const char *Mine = "elo/friend"; // where the ones of a friend are plugged in: they do not go back to the friend

// The ones of the friend, made by the kernel. They look like the controller of
// an Xbox 360, which every game knows.
class LinuxPadsOut : public PadsOut {
    const Shake shake;
    struct One { int fd = -1; PadState was; std::map<int, ff_effect> plays; int64_t until = 0; int turn = -1; };
    One all[PadsMost];
    std::mutex lock;
    std::thread work;
    std::atomic<bool> stop{false};
    int bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    void ring() { eventfd_write(bell, 1); }
    static void emit_(int fd, int type, int code, int value)
    {
        input_event e{};
        e.type = uint16_t(type), e.code = uint16_t(code), e.value = value;
        if (::write(fd, &e, sizeof e) < 0) {} // full: the next state says it again
    }
    static int open_one()
    {
        int fd = ::open("/dev/uinput", O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) return -1;
        bool ok = true;
        for (int e : {EV_KEY, EV_ABS, EV_FF}) ok &= !ioctl(fd, UI_SET_EVBIT, e);
        for (auto &k : pad_keys) ok &= !ioctl(fd, UI_SET_KEYBIT, k.code);
        ok &= !ioctl(fd, UI_SET_FFBIT, FF_RUMBLE), ok &= !ioctl(fd, UI_SET_PHYS, Mine);
        auto axis = [&](int code, int lo, int hi, int fuzz, int flat) {
            uinput_abs_setup a{};
            a.code = uint16_t(code), a.absinfo.minimum = lo, a.absinfo.maximum = hi, a.absinfo.fuzz = fuzz, a.absinfo.flat = flat;
            ok &= !ioctl(fd, UI_ABS_SETUP, &a);
        };
        for (int a : {ABS_X, ABS_Y, ABS_RX, ABS_RY}) axis(a, -32768, 32767, 16, 128);
        axis(ABS_Z, 0, 255, 0, 0), axis(ABS_RZ, 0, 255, 0, 0), axis(ABS_HAT0X, -1, 1, 0, 0), axis(ABS_HAT0Y, -1, 1, 0, 0);
        uinput_setup s{};
        s.id.bustype = BUS_USB, s.id.vendor = 0x045e, s.id.product = 0x028e, s.id.version = 0x0114, s.ff_effects_max = 16;
        strcpy(s.name, "Microsoft X-Box 360 pad");
        if (ok && !ioctl(fd, UI_DEV_SETUP, &s) && !ioctl(fd, UI_DEV_CREATE)) return fd;
        return ::close(fd), -1;
    }
    void shut(One &o) { if (o.fd >= 0) ioctl(o.fd, UI_DEV_DESTROY), ::close(o.fd); o = One(); }
    // games ask for the rumble here
    void run()
    {
        while (!stop) {
            pollfd p[PadsMost + 1] = {{bell, POLLIN, 0}};
            int64_t wait = 1000, now = ms_now();
            std::vector<std::pair<int, std::pair<uint8_t, uint8_t>>> say;
            {
                std::lock_guard<std::mutex> g(lock);
                for (int i = 0; i < PadsMost; i++) {
                    One &o = all[i];
                    p[i + 1] = {o.fd, POLLIN, 0}; // -1 is left out
                    if (o.until && now >= o.until) o.until = 0, say.push_back({i, {0, 0}});
                    if (o.until) wait = std::min(wait, o.until - now);
                }
            }
            for (auto &s : say) if (shake) shake(s.first, s.second.first, s.second.second);
            say.clear();
            if (poll(p, PadsMost + 1, int(wait)) <= 0) continue;
            eventfd_t n;
            if (p[0].revents) eventfd_read(bell, &n);
            {
                std::lock_guard<std::mutex> g(lock);
                for (int i = 0; i < PadsMost; i++) if (all[i].fd >= 0 && all[i].fd == p[i + 1].fd && p[i + 1].revents & POLLIN) {
                    One &o = all[i];
                    input_event e;
                    while (::read(o.fd, &e, sizeof e) == sizeof e) {
                        if (e.type == EV_UINPUT && e.code == UI_FF_UPLOAD) {
                            uinput_ff_upload u{};
                            u.request_id = uint32_t(e.value);
                            if (ioctl(o.fd, UI_BEGIN_FF_UPLOAD, &u)) continue;
                            o.plays[u.effect.id] = u.effect, u.retval = 0;
                            ioctl(o.fd, UI_END_FF_UPLOAD, &u);
                            if (o.until && o.turn == u.effect.id) play(o, u.effect.id, say, i); // stronger or weaker while it goes on
                        } else if (e.type == EV_UINPUT && e.code == UI_FF_ERASE) {
                            uinput_ff_erase u{};
                            u.request_id = uint32_t(e.value);
                            if (ioctl(o.fd, UI_BEGIN_FF_ERASE, &u)) continue;
                            o.plays.erase(int(u.effect_id)), u.retval = 0;
                            ioctl(o.fd, UI_END_FF_ERASE, &u);
                            if (o.turn == int(u.effect_id) && o.until) o.until = 0, say.push_back({i, {0, 0}});
                        } else if (e.type == EV_FF && o.plays.count(e.code)) {
                            if (e.value) play(o, e.code, say, i);
                            else if (o.turn == e.code) o.until = 0, say.push_back({i, {0, 0}});
                        }
                    }
                }
            }
            for (auto &s : say) if (shake) shake(s.first, s.second.first, s.second.second);
        }
    }
    static void play(One &o, int id, std::vector<std::pair<int, std::pair<uint8_t, uint8_t>>> &say, int i)
    {
        const ff_effect &f = o.plays[id];
        o.turn = id, o.until = ms_now() + (f.replay.length ? std::min<int>(f.replay.length, 10000) : 10000);
        if (f.type == FF_RUMBLE) say.push_back({i, {uint8_t(f.u.rumble.strong_magnitude >> 8), uint8_t(f.u.rumble.weak_magnitude >> 8)}});
    }
public:
    explicit LinuxPadsOut(Shake f) : shake(std::move(f)) { work = std::thread([this] { run(); }); }
    ~LinuxPadsOut() override
    {
        stop = true, ring(), work.join();
        for (One &o : all) shut(o);
        ::close(bell);
    }
    bool set(int n, const PadState &p) override
    {
        std::lock_guard<std::mutex> g(lock);
        One &o = all[n];
        if (!p.on) return shut(o), ring(), true;
        if (o.fd < 0) {
            if ((o.fd = open_one()) < 0) return false;
            ring();
        }
        const PadState w = o.was;
        for (auto &k : pad_keys) if ((p.buttons ^ w.buttons) & k.bit) emit_(o.fd, EV_KEY, k.code, !!(p.buttons & k.bit));
        auto axis = [&](int code, int now, int was) { if (now != was) emit_(o.fd, EV_ABS, code, now); };
        auto hat = [](uint16_t b, int less, int more) { return (b & more ? 1 : 0) - (b & less ? 1 : 0); };
        axis(ABS_X, p.lx, w.lx), axis(ABS_Y, ~p.ly, ~w.ly), axis(ABS_RX, p.rx, w.rx), axis(ABS_RY, ~p.ry, ~w.ry), axis(ABS_Z, p.lt, w.lt), axis(ABS_RZ, p.rt, w.rt);
        axis(ABS_HAT0X, hat(p.buttons, PadState::Left, PadState::Right), hat(w.buttons, PadState::Left, PadState::Right)), axis(ABS_HAT0Y, hat(p.buttons, PadState::Up, PadState::Down), hat(w.buttons, PadState::Up, PadState::Down));
        emit_(o.fd, EV_SYN, SYN_REPORT, 0);
        o.was = p;
        return true;
    }
};
PadsOut *PadsOut::make(Shake shake) { return new LinuxPadsOut(std::move(shake)); }
bool PadsOut::possible()
{
    int fd = ::open("/dev/uinput", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0) ::close(fd);
    return fd >= 0;
}

// The real ones. The kernel gives the same numbers to the same buttons for every
// controller that it knows, those of Xbox, PlayStation and Nintendo among them.
class LinuxPadsIn : public PadsIn {
    const News news;
    struct One {
        int fd = -1, effect = -1;
        std::string path;
        PadState now, said;
        input_absinfo range[ABS_CNT] = {};
        bool has[ABS_CNT] = {}, swapped = false, dirty = false; // swapped: of the two upper ones the first is the top one, as on a PlayStation
        int rx = ABS_RX, ry = ABS_RY, lt = ABS_Z, rt = ABS_RZ;
        uint8_t strong = 0, weak = 0;
    };
    One all[PadsMost];
    std::mutex lock;
    std::thread work;
    std::atomic<bool> stop{false};
    int bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    static bool bit(const unsigned long *b, int n) { return b[size_t(n) / (8 * sizeof *b)] >> (size_t(n) % (8 * sizeof *b)) & 1; }
    static bool look(One &o, const std::string &path)
    {
        unsigned long keys[KEY_CNT / (8 * sizeof(long)) + 1] = {}, axes[ABS_CNT / (8 * sizeof(long)) + 1] = {};
        char phys[64] = "";
        input_id id{};
        int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK); // then it does not rumble
        if (fd < 0) return false;
        ioctl(fd, EVIOCGPHYS(sizeof phys - 1), phys), ioctl(fd, EVIOCGID, &id);
        bool ok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) > 0 && ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes) > 0 && bit(keys, BTN_GAMEPAD) && bit(axes, ABS_X) && bit(axes, ABS_Y)
            && strcmp(phys, Mine) && !(id.vendor == 0x28de && id.product == 0x11ff); // not the copy that Steam makes of the same one
        if (!ok) return ::close(fd), false;
        o = One(), o.fd = fd, o.path = path, o.swapped = id.vendor == 0x054c || id.vendor == 0x057e;
        for (int a = 0; a < ABS_CNT; a++) if (bit(axes, a)) o.has[a] = !ioctl(fd, EVIOCGABS(unsigned(a)), &o.range[a]) && o.range[a].maximum > o.range[a].minimum;
        if (o.has[ABS_GAS] || o.has[ABS_BRAKE]) o.lt = ABS_BRAKE, o.rt = ABS_GAS; // Xbox over Bluetooth
        if (!o.has[ABS_RX]) o.rx = ABS_Z, o.ry = ABS_RZ;
        for (int a = 0; a < ABS_CNT; a++) if (o.has[a]) axis(o, a, o.range[a].value);
        o.now.on = o.dirty = true;
        return true;
    }
    static void axis(One &o, int code, int v)
    {
        const input_absinfo &r = o.range[code];
        if (!o.has[code]) return;
        double at = (double(v) - r.minimum) / (double(r.maximum) - r.minimum), side = at * 2 - 1; // 0 to 1, -1 to 1
        if (std::abs(side) * (r.maximum - r.minimum) < r.flat * 2.) side = 0;
        auto stick = [&](bool up) { return int16_t(std::clamp(int(side * 32767 * (up ? -1 : 1)), -32767, 32767)); };
        PadState &p = o.now;
        auto pair = [&](uint16_t less, uint16_t more, double s) { p.buttons = uint16_t((p.buttons & ~(less | more)) | (s < -.5 ? less : s > .5 ? more : 0)); };
        if (code == ABS_X) p.lx = stick(false);
        else if (code == ABS_Y) p.ly = stick(true);
        else if (code == o.rx) p.rx = stick(false);
        else if (code == o.ry) p.ry = stick(true);
        else if (code == o.lt) p.lt = uint8_t(at * 255 + .5);
        else if (code == o.rt) p.rt = uint8_t(at * 255 + .5);
        else if (code == ABS_HAT0X) pair(PadState::Left, PadState::Right, side);
        else if (code == ABS_HAT0Y) pair(PadState::Up, PadState::Down, side);
    }
    static void key(One &o, int code, bool on)
    {
        uint16_t b = 0;
        for (auto &k : pad_keys) if (k.code == code) b = k.bit;
        if (o.swapped && b & (PadState::X | PadState::Y)) b ^= PadState::X | PadState::Y;
        if (code == BTN_DPAD_UP) b = PadState::Up;
        if (code == BTN_DPAD_DOWN) b = PadState::Down;
        if (code == BTN_DPAD_LEFT) b = PadState::Left;
        if (code == BTN_DPAD_RIGHT) b = PadState::Right;
        if (code == BTN_TL2 && !o.has[o.lt]) o.now.lt = on ? 255 : 0;
        if (code == BTN_TR2 && !o.has[o.rt]) o.now.rt = on ? 255 : 0;
        o.now.buttons = on ? o.now.buttons | b : uint16_t(o.now.buttons & ~b);
    }
    static void forget(One &o)
    {
        if (o.fd >= 0) ::close(o.fd);
        PadState was = o.said;
        o = One(), o.said = was, o.dirty = true; // off is news too
    }
    void search()
    {
        DIR *d = opendir("/dev/input");
        if (!d) return;
        while (dirent *e = readdir(d)) {
            if (strncmp(e->d_name, "event", 5)) continue;
            std::string p = std::string("/dev/input/") + e->d_name;
            One *room = nullptr;
            bool mine = false;
            for (One &o : all) if (o.fd >= 0 && o.path == p) mine = true; else if (o.fd < 0 && !room) room = &o;
            if (mine || !room) continue;
            PadState was = room->said;
            if (look(*room, p)) room->said = was;
        }
        closedir(d);
    }
    void run()
    {
        int64_t next = 0;
        while (!stop) {
            pollfd p[PadsMost + 1] = {{bell, POLLIN, 0}};
            std::vector<std::pair<int, PadState>> say;
            {
                std::lock_guard<std::mutex> g(lock);
                if (ms_now() >= next) search(), next = ms_now() + 1500;
                for (int i = 0; i < PadsMost; i++) {
                    One &o = all[i];
                    p[i + 1] = {o.fd, POLLIN, 0};
                    if (std::exchange(o.dirty, false) && o.now != o.said) o.said = o.now, say.push_back({i, o.now});
                }
            }
            for (auto &s : say) if (news) news(s.first, s.second);
            if (poll(p, PadsMost + 1, 400) <= 0) continue;
            eventfd_t n;
            if (p[0].revents) eventfd_read(bell, &n);
            std::lock_guard<std::mutex> g(lock);
            for (int i = 0; i < PadsMost; i++) if (all[i].fd >= 0 && all[i].fd == p[i + 1].fd && p[i + 1].revents) {
                One &o = all[i];
                input_event e[32];
                ssize_t k = ::read(o.fd, e, sizeof e);
                if (k <= 0 && errno != EAGAIN) { forget(o); continue; } // unplugged
                for (ssize_t j = 0; j < k / ssize_t(sizeof *e); j++) {
                    if (e[j].type == EV_ABS && e[j].code < ABS_CNT) axis(o, e[j].code, e[j].value);
                    else if (e[j].type == EV_KEY) key(o, e[j].code, e[j].value);
                    else if (e[j].type == EV_SYN) o.dirty = true;
                }
            }
        }
    }
public:
    explicit LinuxPadsIn(News f) : news(std::move(f)) { work = std::thread([this] { run(); }); }
    ~LinuxPadsIn() override
    {
        stop = true, eventfd_write(bell, 1), work.join();
        for (int i = 0; i < PadsMost; i++) if (all[i].fd >= 0) LinuxPadsIn::shake(i, 0, 0), ::close(all[i].fd);
        ::close(bell);
    }
    void shake(int n, uint8_t strong, uint8_t weak) override
    {
        if (n < 0 || n >= PadsMost) return;
        std::lock_guard<std::mutex> g(lock);
        One &o = all[n];
        if (o.fd < 0 || (o.strong == strong && o.weak == weak)) return;
        ff_effect f{};
        f.type = FF_RUMBLE, f.id = int16_t(o.effect), f.u.rumble.strong_magnitude = uint16_t(strong * 257), f.u.rumble.weak_magnitude = uint16_t(weak * 257), f.replay.length = 10000;
        o.strong = strong, o.weak = weak;
        if (ioctl(o.fd, EVIOCSFF, &f) < 0) return; // this one does not rumble
        o.effect = f.id;
        input_event e{};
        e.type = EV_FF, e.code = uint16_t(f.id), e.value = strong || weak;
        if (::write(o.fd, &e, sizeof e) < 0) {}
    }
};
PadsIn *PadsIn::make(News news) { return new LinuxPadsIn(std::move(news)); }

// -------------------------------------------------------- whoever sits at this PC
// Wayland shows the mouse and the keyboard only to the window in front. A small
// service may look at them, and says when somebody touched one: see owner.c.
class LinuxOwner : public Owner {
    const Did did;
    std::thread work;
    std::atomic<bool> stop{false}, looks{false};
    int bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    static std::string place() { const char *p = getenv("ELO_OWNER"); return p ? p : "/run/elo/owner.sock"; }
    static int call()
    {
        const std::string p = place();
        sockaddr_un a{};
        const int fd = p.size() < sizeof a.sun_path ? ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0) : -1;
        a.sun_family = AF_UNIX, memcpy(a.sun_path, p.c_str(), std::min(p.size(), sizeof a.sun_path - 1));
        if (fd < 0 || !::connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof a)) return fd;
        return ::close(fd), -1;
    }
    void run()
    {
        int fd = -1;
        for (int64_t next = 0; !stop;) {
            if (fd < 0 && ms_now() >= next) fd = call(), next = ms_now() + 3000;
            pollfd p[2] = {{bell, POLLIN, 0}, {fd, POLLIN, 0}}; // -1 is left out
            if (poll(p, 2, fd < 0 ? int(std::max<int64_t>(1, next - ms_now())) : -1) <= 0 || !p[1].revents) continue;
            char b[64];
            const ssize_t n = ::read(fd, b, sizeof b);
            if (n <= 0) { ::close(fd), fd = -1, looks = false; continue; } // it is tried again
            bool any = false, alarm = false;
            for (ssize_t i = 0; i < n; i++) {
                if (b[i] == 'r' || b[i] == 'n') looks = b[i] == 'r';
                any |= b[i] == 't' || b[i] == '!', alarm |= b[i] == '!';
            }
            if (any) did(alarm);
        }
        if (fd >= 0) ::close(fd);
    }
public:
    explicit LinuxOwner(Did f) : did(std::move(f)) { work = std::thread([this] { run(); }); }
    ~LinuxOwner() override { stop = true, eventfd_write(bell, 1), work.join(), ::close(bell); }
    bool sees() const override { return looks; }
    static bool there() { return !access(place().c_str(), F_OK); }
};
Owner *Owner::make(Did did) { return new LinuxOwner(std::move(did)); }
bool Owner::possible() { return LinuxOwner::there(); }
