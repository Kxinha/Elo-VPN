/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#pragma once
#include "control.h"
#include "video.h"
#include <QPoint>
#include <QSize>
#include <QStringList>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <vector>
#include <QImage>

// Where the picture of a shared screen comes from. On Linux the desktop itself
// asks the person what to show (the ScreenCast portal) and PipeWire brings it;
// on Windows Elo shows the list. The newest picture waits here for the encoder:
// one that nobody took is replaced, never queued.
class Capture {
public:
    struct Want {
        int fps = 30;
        QString sound;       // what Hearing gets
        quintptr target = 0; // Windows: the monitor or the window
        bool window = false;
        bool away = false;   // the PC is used from far away: hands() work, and pointer() says where the mouse is
        bool settle = false; // of that one: only the question of the desktop, so that it is not in the way later
        bool again = false;  // in the place of a stale one
    };
    struct Frame {
        std::vector<uint8_t> data;
        Picture p;
    };
    // called in the thread of the interface
    std::function<void(bool window)> ready;
    std::function<void(QString why)> failed; // no text: the person changed their mind
    std::function<void()> over;              // the window closed, or the desktop stopped it
    std::function<void()> stale;             // of one that is used from far away: the screens of this PC changed, a new one has to take its place
    std::function<void()> changed;           // of that one too: barred() says something else now
    virtual ~Capture() = default;
    virtual void start(const Want &w) = 0;
    virtual void speed(int fps) = 0;         // from now on
    bool take(Frame &f, int ms)
    {
        std::unique_lock<std::mutex> l(lock);
        if (!news.wait_for(l, std::chrono::milliseconds(ms), [this] { return fresh; })) return false;
        fresh = false, std::swap(f, newest);
        // some systems bring a still screen again and again: that is no news
        const Picture &a = f.p, &b = newest.p;
        return a.w != b.w || a.h != b.h || a.rgb != b.rgb || f.data != newest.data;
    }
    static Capture *make(bool away = false); // away: what Want::away will say
    static bool possible(QString *why); // whether this PC can share at all
    static QString asks();              // what the desktop asks before somebody may use this PC from far away; empty: nothing
    static bool chosen(bool again = false); // the person marked some of the screens there, once, and is not asked any more. again: from now on it is

    // For somebody who uses this PC from far away. The pointer is not in the
    // picture when the system can leave it out: where it is and how it looks go
    // apart, so that it moves there without waiting for a picture.
    struct Pointer {
        bool apart = false;  // it is not in the picture
        bool seen = true;    // a game hides it
        double x = 0, y = 0; // 0 to 1
        int shape = 0;       // grows when it looks different
        QImage image;        // straight alpha, in points of the screen; none yet when shape is 0
        QPoint hot;
        bool operator==(const Pointer &p) const { return apart == p.apart && seen == p.seen && x == p.x && y == p.y && shape == p.shape; }
    };
    void pointer_to(std::function<void(const Pointer &)> f) // from now on, from any thread; first where it is now
    {
        std::lock_guard<std::mutex> g(pointing);
        tell_pointer = std::move(f);
        if (tell_pointer) tell_pointer(is);
    }
    virtual std::shared_ptr<control::Hands> hands() { return {}; } // none: this system only shows it
    virtual QList<QSize> screens() { return {}; }                  // the ones it can change to, from left to right: only their shape is right with every scale
    virtual int screen() { return 0; }
    virtual void screen(int) {}                                    // in the thread of the interface
    // Windows: why the friend cannot go on there. The window in front runs as
    // administrator, and takes nothing from a program like this one; something is
    // asked on a desktop of its own, as that permission is; or the PC is locked.
    enum { Open, Above, Asks, Locked };
    virtual int barred() { return Open; }
    virtual void admin(const std::shared_ptr<control::Admin> &) {} // with it the first two are no obstacle; null: not any more

    struct Target { quintptr id; bool window; QString name; QImage picture; };
    static std::vector<Target> targets();    // Windows

protected:
    void none_yet() { std::lock_guard<std::mutex> g(lock); fresh = false; } // what waits is of another screen
    void point(const std::function<void(Pointer &)> &change)
    {
        std::lock_guard<std::mutex> g(pointing);
        Pointer was = is;
        change(is);
        if (!(is == was) && tell_pointer) tell_pointer(is);
    }
    // rows from top to bottom; turn: quarter turns clockwise that make it upright
    void put(const uint8_t *data, int w, int h, int stride, bool rgb, int turn = 0);
    std::mutex lock;
    std::condition_variable news;
    Frame newest;
    bool fresh = false;
private:
    std::mutex pointing;
    Pointer is;
    std::function<void(const Pointer &)> tell_pointer;
};

// Its sound, which does not depend on the picture: each one can change while the
// other goes on.
class Hearing {
public:
    // what: empty: nothing. All: the whole PC without Elo. NoTalk: also without
    // the talk apps. Window: on Windows, the program of that window. Else one
    // program, by the key that programs() gives.
    static constexpr const char *All = "*", *NoTalk = "!talk", *Window = "!window";
    std::function<void(const int16_t *pcm, unsigned frames)> out; // called from any thread: 48 kHz, two channels
    virtual ~Hearing() = default;
    // again, to change it. False, and why, when this PC cannot: then it stays as it was
    virtual bool hear(const QString &what, quintptr window, QString *why) = 0;
    static Hearing *make();
    struct Program { QString key, name; };
    static std::vector<Program> programs(); // who plays something now
};
