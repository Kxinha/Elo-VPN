/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Using the PC of a friend: what the mouse, the keyboard and the controller do
// here, on its way there. It goes back over the connection of the screen, see
// screen_ui.h. Each message is a letter and as many bytes as that letter has:
//   a       a picture was shown          p r     out of sight here, and back
//   m x y   the mouse, 0 to 65535 of the picture
//   d x y   the mouse moved by so much, for games that hide the pointer
//   b n on  a button: 0 left, 1 right, 2 middle, 3 back, 4 forward
//   w x y   the wheel, 120 for each step, down and to the right
//   k code on   a key by its place, as Linux numbers them; on 2: still held
//   g n on, buttons, two triggers, two sticks   a controller, as XInput has it
//   z       let go of everything
//   s n     another screen, please       q height speed share    another quality
// Whoever is controlled decides what of it counts: nothing here is trusted.
class QWindow;
namespace control {
enum { Mouse = 1, Keys = 2, Pad = 4, All = 7, PadsMost = 4 }; // the same bits as in chat.h
inline int size_of(uint8_t kind) // without the letter; -1: not one of these
{
    switch (kind) {
    case 'a': case 'p': case 'r': case 'z': return 0;
    case 's': return 1;
    case 'b': return 2;
    case 'k': return 3;
    case 'm': case 'd': case 'w': case 'q': return 4;
    case 'g': return 14;
    default: return -1;
    }
}
enum { SizeMost = 14 };
inline void put16(uint8_t *b, int v) { b[0] = uint8_t(v >> 8), b[1] = uint8_t(v); }
inline int get16(const uint8_t *b) { return b[0] << 8 | b[1]; }
inline int gets16(const uint8_t *b) { return int16_t(get16(b)); }

struct PadState {
    // the buttons of XInput: up, down, left, right, start, back, the two sticks,
    // the two shoulders, guide, and from 0x1000 on A B X Y by their places
    enum { Up = 1, Down = 2, Left = 4, Right = 8, Start = 0x10, Back = 0x20, LS = 0x40, RS = 0x80, LB = 0x100, RB = 0x200, Guide = 0x400, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000 };
    bool on = false;
    uint16_t buttons = 0;
    uint8_t lt = 0, rt = 0;
    int16_t lx = 0, ly = 0, rx = 0, ry = 0; // up and to the right are positive
    bool operator==(const PadState &p) const { return on == p.on && buttons == p.buttons && lt == p.lt && rt == p.rt && lx == p.lx && ly == p.ly && rx == p.rx && ry == p.ry; }
    bool operator!=(const PadState &p) const { return !(*this == p); }
    bool still() const // nobody plays with it. An old stick does not quite come back to the middle
    {
        auto off = [](int v) { return v > 12000 || v < -12000; };
        return !on || (!buttons && lt < 60 && rt < 60 && !off(lx) && !off(ly) && !off(rx) && !off(ry));
    }
    void write(uint8_t *b) const { b[0] = on, put16(b + 1, buttons), b[3] = lt, b[4] = rt, put16(b + 5, lx), put16(b + 7, ly), put16(b + 9, rx), put16(b + 11, ry); }
    static PadState read(const uint8_t *b)
    {
        PadState p;
        if (!(p.on = b[0])) return p;
        p.buttons = uint16_t(get16(b + 1)), p.lt = b[3], p.rt = b[4];
        p.lx = int16_t(get16(b + 5)), p.ly = int16_t(get16(b + 7)), p.rx = int16_t(get16(b + 9)), p.ry = int16_t(get16(b + 11));
        return p;
    }
};

// Keys by their place on the keyboard. Up to 83 the number of Linux and the scan
// code of a PC are the same; these are the others that may be pressed from far
// away. What turns the PC off is not among them.
struct Place { uint16_t key, scan; }; // 0x100: a scan code that begins with E0
inline constexpr Place places[] = {
    {86, 0x56}, {87, 0x57}, {88, 0x58}, {89, 0x73}, {92, 0x79}, {93, 0x70}, {94, 0x7b}, {96, 0x11c}, {97, 0x11d}, {98, 0x135}, {99, 0x137}, {100, 0x138},
    {102, 0x147}, {103, 0x148}, {104, 0x149}, {105, 0x14b}, {106, 0x14d}, {107, 0x14f}, {108, 0x150}, {109, 0x151}, {110, 0x152}, {111, 0x153},
    {113, 0x120}, {114, 0x12e}, {115, 0x130}, {117, 0x59}, {119, 0x145}, {121, 0x7e}, {124, 0x7d}, {125, 0x15b}, {126, 0x15c}, {127, 0x15d},
    {140, 0x121}, {155, 0x16c}, {158, 0x16a}, {159, 0x169}, {163, 0x119}, {164, 0x122}, {165, 0x110}, {166, 0x124}, {172, 0x132}, {173, 0x167},
    {183, 0x64}, {184, 0x65}, {185, 0x66}, {186, 0x67}, {187, 0x68}, {188, 0x69}, {189, 0x6a}, {190, 0x6b}, {191, 0x6c}, {192, 0x6d}, {193, 0x6e}, {194, 0x76}};
enum { KeysMost = 256, PauseKey = 119, NumKey = 69, AlarmKey = 61 /* F3 */ };
inline int scan_of(int key) // 0: no such key
{
    if (key >= 1 && key <= 83) return key;
    for (const Place &p : places) if (p.key == key) return p.scan;
    return 0;
}
inline int key_of(int scan)
{
    if (scan >= 1 && scan <= 83) return scan;
    for (const Place &p : places) if (p.scan == scan) return p.key;
    return 0;
}

// as Windows tells programs of a key: there Pause and Num Lock are the other way around
inline int key_of_windows(unsigned code)
{
    int scan = int(code & 0xff) | (code & 0x100 || (code & 0xff00) == 0xe000 ? 0x100 : 0);
    return key_of((scan & 0xff) == 0x45 ? scan ^ 0x100 : scan);
}

// The image of a pointer is small and mostly empty. Equal points in a row go as
// one, after how many they are, less one. What comes out is never larger than the
// size that both know, whatever the other side sends.
inline std::vector<uint8_t> pack_points(const uint8_t *p, int points)
{
    std::vector<uint8_t> o;
    for (int i = 0, n; i < points; i += n) {
        for (n = 1; n < 256 && i + n < points && !memcmp(p + i * 4, p + (i + n) * 4, 4);) n++;
        o.push_back(uint8_t(n - 1)), o.insert(o.end(), p + i * 4, p + i * 4 + 4);
    }
    return o;
}
inline bool unpack_points(const uint8_t *b, size_t n, uint8_t *to, int points) // exactly so many, or it is wrong
{
    for (; n >= 5; b += 5, n -= 5) {
        int k = b[0] + 1;
        if (k > points) return false;
        for (points -= k; k--; to += 4) memcpy(to, b + 1, 4);
    }
    return !n && !points;
}

// The mouse and the keyboard of this PC, moved by a program. Called from any thread.
class Hands {
public:
    virtual ~Hands() = default;
    virtual void at(double x, double y) = 0;  // 0 to 1 of the screen that is shown
    virtual void by(int dx, int dy) = 0;
    virtual void button(int n, bool on) = 0;
    virtual void wheel(int dx, int dy) = 0;
    virtual void key(int code, bool on, bool again) = 0;
};
// Controllers that only exist in this PC, one for each of the friend.
class PadsOut {
public:
    using Shake = std::function<void(int n, uint8_t strong, uint8_t weak)>; // a game wants it to rumble; from any thread
    virtual ~PadsOut() = default;
    virtual bool set(int n, const PadState &p) = 0; // false: this PC cannot
    static PadsOut *make(Shake shake);
    static bool possible(); // now, without installing or allowing anything
};
// The controllers that are plugged in here.
class PadsIn {
public:
    using News = std::function<void(int n, const PadState &p)>; // from a thread of its own, only when something changed
    virtual ~PadsIn() = default;
    virtual void shake(int n, uint8_t strong, uint8_t weak) = 0;
    static PadsIn *make(News news);
};

// Whoever sits at this PC, while a friend uses it: that person comes first, and
// has a key that throws the friend out. What the friend does is not among this,
// also when Windows tells programs of both. Only while it is there: on Linux a
// small service looks at the mouse and the keyboard, see owner.c.
class Owner {
public:
    using Did = std::function<void(bool alarm)>; // from a thread of its own, ten times a second at most. alarm: Ctrl and F3
    virtual ~Owner() = default;
    virtual bool sees() const = 0;  // false: not yet, or this PC does not let it
    static Owner *make(Did did);
    static bool possible();         // now, without starting anything
};
enum : unsigned { Theirs = 0x456c6f31 }; // on Windows all that a friend does carries it
// Windows, while a friend may also use what belongs to the administrator: the
// small helper that the service brings for it, see win/admin.c. The capture shows
// what it sees, and the hands press through it.
class Admin {
public:
    virtual ~Admin() = default;
    virtual void end() = 0;         // no more news after this
    // two: its pipes, as the service said it. did: as the one of Owner. over: it
    // ended by itself. Both from a thread of its own
    static std::shared_ptr<Admin> make(const std::string &two, Owner::Did did, std::function<void()> over);
};

// The mouse and the keyboard of this PC while they work in the other one: also
// the keys that the desktop keeps for itself, and the mouse without an edge.
class Grip {
public:
    std::function<void(double dx, double dy)> moved;         // while it is locked
    // Windows: all of them come here, before anybody else sees them, from a thread
    // of its own. letter: what is written on the key, 0 when it is no letter
    std::function<void(int key, char letter, bool on, bool again)> pressed;
    virtual ~Grip() = default;
    virtual void keys(bool on) = 0;
    virtual bool lock(bool on) = 0; // false: this system cannot, it has to be put back in the middle each time
    static Grip *make(QWindow *of);
};

// What the friend does, as far as this PC lets it. It remembers what is held, so
// that nothing stays pressed when the friend leaves or may not go on.
class Puppet {
public:
    enum { Patience = 3000 };       // ms after the last thing that the person at this PC did
    std::function<void(int n)> screen;
    std::function<void(int height, int fps, int share)> quality;
    void shakes(PadsOut::Shake f) { std::lock_guard<std::mutex> g(shaking); shake = std::move(f); }
    std::shared_ptr<Hands> hands() { std::lock_guard<std::mutex> g(lock); return h; }
    void use(std::shared_ptr<Hands> with) { std::lock_guard<std::mutex> g(lock); drop(All), h = std::move(with); }
    int may() const { return can; }
    void allow(int what) // from now on
    {
        std::lock_guard<std::mutex> g(lock);
        drop(can & ~what), can = what & All, no_pads = false; // that may have been solved since
    }
    void release() { std::lock_guard<std::mutex> g(lock); drop(All); }
    // Somebody here uses the mouse, the keyboard or a controller. What the friend
    // holds is let go, and the mouse and the keyboard of the friend do nothing until
    // that person was still for a moment. Then they have to press again: what is in
    // front by now may not be what they meant. A controller of the friend goes on,
    // or two people could not play together. True: the friend waits from now on.
    bool here() { std::lock_guard<std::mutex> g(lock); return mine(); }
    bool here(int n, const PadState &p) // a controller only says what changes, and may be held for long
    {
        std::lock_guard<std::mutex> g(lock);
        const bool first = !left();
        const unsigned was = busy;
        busy = p.still() ? was & ~(1u << n) : was | 1u << n;
        if (was | busy) mine(), busy_at = clock();
        return first && left();
    }
    int waits() { std::lock_guard<std::mutex> g(lock); return int(left()); } // ms that it still takes at least, 0: the friend may
    void go_on() { std::lock_guard<std::mutex> g(lock); until = busy = 0; }
    // Windows does not say who pressed the keys that throw the friend out: they may
    // be those of the friend, meant for something in this PC
    static bool their_alarm() { return clock() - alarm_at < 500; }
    // nor does X11 say who clicked a button of Elo here
    static bool their_click() { return clock() - click_at < 1000; }
    ~Puppet() { release(); }
    // all the bytes that came, in pieces of any size. False: this is not from an Elo
    template <class Shown> bool feed(const uint8_t *b, size_t n, Shown other)
    {
        while (n) {
            if (!have) kind = *b, need = size_of(kind), at = 0, have = true, b++, n--;
            if (need < 0) return false;
            size_t k = std::min(n, size_t(need - at));
            memcpy(body + at, b, k), at += int(k), b += k, n -= k;
            if (at < need) return true;
            have = false;
            if (kind == 'a' || kind == 'p' || kind == 'r') other(char(kind));
            else order();
        }
        return true;
    }
private:
    std::mutex lock, shaking;
    PadsOut::Shake shake;
    std::shared_ptr<Hands> h;
    std::unique_ptr<PadsOut> pads;
    std::atomic<int> can{0};
    static inline std::atomic<int64_t> alarm_at{-1000000}, click_at{-1000000}; // when the friend pressed that key, and a button of the mouse or let go of it
    int64_t until = 0, busy_at = 0; // the friend waits until then
    unsigned busy = 0;              // controllers of this PC that somebody plays with
    static int64_t clock() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    int64_t left() const // one that is broken, and always says the same, does not count for ever
    {
        if (!until) return 0;
        const int64_t now = clock();
        return busy && now - busy_at < 60000 ? int64_t(Patience) : std::max<int64_t>(0, until - now);
    }
    bool mine()
    {
        const bool first = !left();
        return drop(Mouse | Keys), until = clock() + Patience, first;
    }
    bool have = false, held[KeysMost] = {}, plugged[PadsMost] = {}, no_pads = false;
    unsigned buttons = 0;
    int need = 0, at = 0;
    uint8_t kind = 0, body[SizeMost] = {};
    void drop(int what)
    {
        if (what & Keys) for (int i = 0; i < KeysMost; i++) if (held[i]) held[i] = false, h ? h->key(i, false, false) : void();
        if (what & Mouse) for (int i = 0; i < 5; i++) if (buttons >> i & 1) buttons &= ~(1u << i), h ? h->button(i, false) : void();
        if (what & Pad) for (int i = 0; i < PadsMost; i++) if (plugged[i]) plugged[i] = false, pads ? void(pads->set(i, PadState())) : void();
    }
    void order()
    {
        std::unique_lock<std::mutex> g(lock);
        const uint8_t *b = body;
        if (kind == 's' || kind == 'q') { // these go elsewhere
            g.unlock();
            if (kind == 's' && screen) screen(b[0]);
            if (kind == 'q' && quality) quality(get16(b), b[2], b[3]);
            return;
        }
        if (kind == 'z') return drop(Mouse | Keys);
        if (kind == 'g') {
            int n = b[0];
            PadState p = PadState::read(b + 1);
            if (!(can & Pad) || n >= PadsMost || (!p.on && !plugged[n]) || no_pads) return;
            if (!pads) pads.reset(PadsOut::make([this](int k, uint8_t s, uint8_t w) { std::lock_guard<std::mutex> l(shaking); if (shake) shake(k, s, w); }));
            if (!pads || !pads->set(n, p)) no_pads = true, plugged[n] = false;
            else plugged[n] = p.on;
            return;
        }
        if (!h || left()) return;
        if (kind == 'k') {
            int code = get16(b);
            bool on = b[2];
            if (!(can & Keys) || code >= KeysMost || !scan_of(code) || (!on && !held[code]) || (b[2] == 2 && !held[code])) return;
            bool again = held[code] && on;
            held[code] = on;
            if (code == AlarmKey) alarm_at = clock();
            return h->key(code, on, again);
        }
        if (!(can & Mouse)) return;
        if (kind == 'm') h->at(get16(b) / 65535., get16(b + 2) / 65535.);
        else if (kind == 'd') h->by(gets16(b), gets16(b + 2));
        else if (kind == 'w') h->wheel(std::clamp(gets16(b), -1200, 1200), std::clamp(gets16(b + 2), -1200, 1200));
        else if (kind == 'b' && b[0] < 5) {
            bool on = b[1];
            if (on == bool(buttons >> b[0] & 1)) return;
            buttons = on ? buttons | 1u << b[0] : buttons & ~(1u << b[0]);
            click_at = clock();
            h->button(b[0], on);
        }
    }
};
}
