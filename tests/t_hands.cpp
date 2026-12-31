// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The mouse and the keyboard of a real desktop, moved the way a friend does it.
//   t_hands target LOG    covers every screen and writes down what comes in
//   t_hands drive LOG [SECONDS [POINTER.png [PICTURE.png]]]   asks the desktop, moves, and reads LOG to see if it arrived
//   t_hands settle SECONDS  only the question of the desktop, as the properties of a friend ask it: after it, drive comes in without one
//   t_hands look SECONDS [PICTURE.png]  shares the screen as in a chat, without the mouse and the keyboard: how large it is, and how many pictures a second
//   t_hands obey SECONDS  asks the desktop, says "ready", and then does each line that comes in: at X Y, by X Y, button N ON, wheel X Y, key CODE ON
//   t_hands sit SECONDS   a friend moves, types and presses Ctrl and F3 all the time, by the rules of Elo, and it says when somebody at this PC does something: nobody else may count. With "grip" at the end that person also uses the PC of somebody else, for the first half of the time
// Run it on a desktop of its own, such as one that exists only inside a
// container: drive opens the other one itself.
#include "../src/capture.h"
#include <QtWidgets>
#include <cmath>
#include <cstdio>
#include <functional>
#include <thread>
#include <unistd.h>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#ifdef Q_OS_WIN
static int place(quint32 code) { return control::key_of_windows(code); }
#else
static int place(quint32 code) { return int(code) - 8; }
#endif
static QFile out;
static void note(const QString &s) { out.write(s.toUtf8() + '\n'), out.flush(); }
class Target : public QWidget {
public:
    int n;
    QPointF mark; // follows the mouse, as a program would do something with it
    int painted = 0;
    explicit Target(int k, QScreen *s) : n(k)
    {
        setMouseTracking(true), setGeometry(s->geometry()), setStyleSheet(QString("background: %1").arg(k ? "#204060" : "#602040"));
        create(), windowHandle()->setScreen(s), showFullScreen();
    }
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::MouseMove || e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::MouseButtonDblClick) {
            auto *m = static_cast<QMouseEvent *>(e);
            if (e->type() == QEvent::MouseMove) mark = m->position(), update();
            note(QString("%1 %2 %3 %4 %5").arg(e->type() == QEvent::MouseMove ? "move" : e->type() == QEvent::MouseButtonRelease ? "up" : "down").arg(n).arg(m->position().x() / width(), 0, 'f', 4).arg(m->position().y() / height(), 0, 'f', 4).arg(int(m->button())));
        } else if (e->type() == QEvent::Wheel) {
            auto *w = static_cast<QWheelEvent *>(e);
            note(QString("wheel %1 %2 %3").arg(n).arg(w->angleDelta().x()).arg(w->angleDelta().y()));
        } else if (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) {
            auto *k = static_cast<QKeyEvent *>(e);
            if (!k->isAutoRepeat()) note(QString("%1 %2 %3").arg(e->type() == QEvent::KeyPress ? "press" : "release").arg(place(k->nativeScanCode())).arg(k->text().isEmpty() || k->text()[0] < ' ' ? "-" : k->text()));
            return true;
        }
        return QWidget::event(e);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        painted++;
        g.setPen(Qt::white), g.setFont(QFont("sans", 40)), g.drawText(rect(), Qt::AlignCenter, QString("%1  %2 x %3").arg(n).arg(width()).arg(height()));
        g.fillRect(QRectF(mark - QPointF(20, 20), QSizeF(40, 40)), Qt::yellow);
        setCursor(n ? Qt::IBeamCursor : Qt::CrossCursor);
    }
};
static int bad;
static void say(bool ok, const char *what, const QString &more = {}) { bad += !ok, printf("%s %s  %s\n", ok ? "PASS" : "FAIL", what, more.toUtf8().constData()), fflush(stdout); }
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QGuiApplication::setDesktopFileName("elo");
    if (argc < 3) return 2;
    if (!strcmp(argv[1], "obey")) {
        std::unique_ptr<Capture> c;
        decltype(c->hands()) h;
        std::mutex m;
        std::thread t;
        int turn = 0;
        std::function<void(bool)> begin = [&](bool again) {
            { std::lock_guard g(m); h = {}; }
            c.reset(Capture::make(true));
            Capture::Want w;
            w.away = true, w.again = again;
            c->failed = [&](const QString &e) { printf("no: %s\n", e.toUtf8().constData()), fflush(stdout), app.exit(1); };
            c->stale = [&] { turn++, QMetaObject::invokeMethod(&app, [&] { begin(true); }, Qt::QueuedConnection); }; // KWin gives a virtual screen the size that is asked for
            c->ready = [&](bool) {
                { std::lock_guard g(m); h = c->hands(); }
                QTimer::singleShot(700, &app, [&, now = ++turn] {
                    if (now != turn || t.joinable()) return;
                    printf("ready\n"), fflush(stdout);
                    t = std::thread([&] {
                        char l[200];
                        while (fgets(l, sizeof l, stdin)) {
                            char what[20] = "";
                            double x = 0, y = 0;
                            std::lock_guard g(m);
                            if (!h || sscanf(l, "%19s %lf %lf", what, &x, &y) < 1) continue;
                            if (!strcmp(what, "at")) h->at(x, y);
                            else if (!strcmp(what, "by")) h->by(int(x), int(y));
                            else if (!strcmp(what, "button")) h->button(int(x), y != 0);
                            else if (!strcmp(what, "wheel")) h->wheel(int(x), int(y));
                            else if (!strcmp(what, "key")) h->key(int(x), y != 0, false);
                        }
                        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
                    });
                });
            };
            c->start(w);
        };
        begin(false), QTimer::singleShot(atoi(argv[2]) * 1000, &app, [] { _exit(3); });
        int r = app.exec();
        if (t.joinable()) t.detach();
        fflush(stdout), _exit(r);
    }
    if (!strcmp(argv[1], "sit")) {
        struct Counted : control::Hands { // what gets through to this PC
            std::shared_ptr<Hands> h;
            std::atomic<int> n{0};
            void at(double x, double y) override { n++, h->at(x, y); }
            void by(int x, int y) override { n++, h->by(x, y); }
            void button(int b, bool on) override { n++, h->button(b, on); }
            void wheel(int x, int y) override { n++, h->wheel(x, y); }
            void key(int c, bool on, bool again) override { n++, h->key(c, on, again); }
        };
        auto hands = std::make_shared<Counted>();
        control::Puppet puppet;
        std::unique_ptr<Capture> c(Capture::make(true));
        std::unique_ptr<control::Owner> owner;
        std::atomic<bool> stop{false};
        std::thread t;
        QElapsedTimer time;
        std::mutex m;
        auto say = [&](const char *what, int n) { std::lock_guard g(m); printf("%6lld %s %d\n", static_cast<long long>(time.elapsed()), what, n), fflush(stdout); };
        Capture::Want w;
        w.away = true, time.start();
        c->failed = [&](const QString &e) { printf("no: %s\n", e.toUtf8().constData()), fflush(stdout), _exit(1); };
        c->ready = [&](bool) {
            if (t.joinable()) return;
            hands->h = c->hands(), puppet.use(hands), puppet.allow(control::All);
            owner.reset(control::Owner::make([&](bool alarm) { if (alarm) say("OUT", 0); else if (puppet.here()) say("somebody is here, after", hands->n.exchange(0)); }));
            t = std::thread([&] {
                auto does = [&](std::initializer_list<uint8_t> b) { puppet.feed(b.begin(), b.size(), [](char) {}); };
                bool waited = false;
                for (int i = 0; !stop; i++) {
                    does({'m', uint8_t(100 + i % 20), 0, 100, 0});
                    if (i % 5 == 1) does({'k', 0, 57, 1}), does({'k', 0, 57, 0}), does({'w', 0, 0, 0, 120});
                    if (i % 10 == 5) for (auto k : {std::pair(29, 1), std::pair(61, 1), std::pair(61, 0), std::pair(29, 0)}) does({'k', 0, uint8_t(k.first), uint8_t(k.second)}), QThread::msleep(20);
                    if (const bool now = puppet.waits(); now != waited) if (!(waited = now)) say("the friend goes on, after", hands->n.exchange(0));
                    QThread::msleep(100);
                }
            });
            say("ready, noticed", owner->sees());
        };
        QWidget far_away; // as the picture of another PC, which has the mouse and the keyboard
        std::unique_ptr<control::Grip> grip;
        if (argc > 3) {
            far_away.resize(500, 300), far_away.show(), far_away.activateWindow(), far_away.raise();
            grip.reset(control::Grip::make(far_away.windowHandle()));
            static int moves_ = 0, keys_ = 0;
            grip->moved = [](double, double) { moves_++; }, grip->pressed = [](int, char, bool, bool) { keys_++; };
            QTimer::singleShot(900, &app, [&] { far_away.activateWindow(), grip->keys(true), grip->lock(true), say("it has the mouse and the keyboard, in front", far_away.isActiveWindow()); });
            QTimer::singleShot(atoi(argv[2]) * 500, &app, [&] { grip->lock(false), grip->keys(false), say("not any more, movements", moves_), say("and keys", keys_); });
        }
        c->start(w), QTimer::singleShot(atoi(argv[2]) * 1000, &app, [&] { app.quit(); });
        app.exec(), stop = true;
        if (t.joinable()) t.join();
        const bool sees = owner && owner->sees();
        owner.reset(), say("the end, the friend did", hands->n), printf("INFO it %s\n", sees ? "sees" : "does not see"), fflush(stdout), _exit(0);
    }
#ifdef Q_OS_WIN
    if (!strcmp(argv[1], "place")) { // N X Y: that screen goes there
        DISPLAY_DEVICEW d{};
        d.cb = sizeof d;
        for (DWORD i = 0, n = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); i++) if (d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP && int(n++) == atoi(argv[2])) {
            DEVMODEW m{};
            m.dmSize = sizeof m, m.dmFields = DM_POSITION, m.dmPosition = {atoi(argv[3]), atoi(argv[4])};
            printf("INFO place %ld\n", ChangeDisplaySettingsExW(d.DeviceName, &m, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr));
        }
        return ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
    }
#endif
    if (!strcmp(argv[1], "settle")) {
        std::unique_ptr<Capture> c(Capture::make(true));
        Capture::Want w;
        w.away = w.settle = true;
        c->failed = [&](const QString &e) { say(false, "the desktop said yes beforehand", e), app.exit(1); };
        c->ready = [&](bool) { QTimer::singleShot(600, &app, [&] { Capture::Frame f; say(!c->take(f, 0), "the desktop said yes beforehand, and no picture was taken"), app.quit(); }); };
        QTimer::singleShot(atoi(argv[2]) * 1000, &app, [] { _exit(3); }), c->start(w);
        const int r = app.exec();
        return c.reset(), r + bad;
    }
    if (!strcmp(argv[1], "look")) {
        std::unique_ptr<Capture> c(Capture::make());
        Capture::Want w;
        w.fps = 60;
        bool ready = false, over = false;
        QString why;
        c->failed = [&](const QString &e) { over = true, why = e; };
        c->over = [&] { over = true; };
        c->ready = [&](bool) { ready = true; };
        auto wait = [&](int ms) { QEventLoop l; QTimer::singleShot(ms, &l, &QEventLoop::quit), l.exec(); };
        QElapsedTimer t;
        t.start(), c->start(w);
        while (!ready && !over && t.elapsed() < atoi(argv[2]) * 1000) wait(20);
        if (!ready) return say(false, "the desktop said yes", over ? "failed: " + why : "no answer"), 1;
        Target seen(0, app.primaryScreen());
        for (t.restart(); t.elapsed() < 1200;) wait(20);
        Capture::Frame f, last;
        int n = 0, at_first = seen.painted;
        for (t.restart(); t.elapsed() < 2000;) { // something moves all the time
            seen.mark = QPointF(100 + t.elapsed() / 4 % 500, 100), seen.update(), wait(1);
            while (c->take(f, 0)) n++, std::swap(f, last);
        }
        const Picture &p = last.p;
        if (argc > 3 && p.w) QImage(last.data.data(), p.w, p.h, p.stride, p.rgb ? QImage::Format_RGBX8888 : QImage::Format_RGB32).save(argv[3]);
        const QScreen *s = app.primaryScreen();
        say(p.w > 0 && std::abs(double(p.w) / p.h - double(s->size().width()) / s->size().height()) < .01, "the screen as it is", QString("%1 x %2, of a screen of %3 x %4, %5 pictures a second of %6").arg(p.w).arg(p.h).arg(s->size().width()).arg(s->size().height()).arg(n / 2).arg((seen.painted - at_first) / 2));
        say(!over, "nothing ended by itself", why);
        return c.reset(), bad != 0;
    }
    if (!strcmp(argv[1], "target")) {
        out.setFileName(argv[2]);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 2;
        int n = 0;
        for (QScreen *s : app.screens()) { auto *t = new Target(n++, s); t->raise(), t->activateWindow(); }
        return app.exec();
    }
    QFile in(argv[2]);
    QProcess target; // only after the yes: it covers the question
    struct Kill { QProcess &p; ~Kill() { p.kill(), p.waitForFinished(500); } } kill{target};
    auto news = [&] { return QString::fromUtf8(in.readAll()).split('\n', Qt::SkipEmptyParts); };
    auto wait = [&](int ms) { QEventLoop l; QTimer::singleShot(ms, &l, &QEventLoop::quit), l.exec(); };
    std::unique_ptr<Capture> c(Capture::make(true));
    Capture::Want w;
    w.fps = 60, w.away = true;
    int over = 0;
    QString why;
    auto screens = [&] { QStringList l; for (QSize z : c->screens()) l << QString("%1 x %2").arg(z.width()).arg(z.height()); return l.join(", ").toUtf8(); };
    c->failed = [&](const QString &e) { over = 2, why = e; };
    c->over = [&] { over = 3, printf("INFO the desktop ended it\n"), fflush(stdout); };
    bool ready = false;
    int stale = 0;
    c->ready = [&](bool) { ready = true; };
    c->stale = [&] { // as the window does it
        stale++, printf("INFO the screens changed: again\n"), fflush(stdout);
        if (qEnvironmentVariableIsSet("STAYS")) return; // to see what the old one still does
        ready = false, w.again = true;
        auto failed = c->failed;
        auto ended = c->over, s = c->stale;
        auto r = c->ready;
        QMetaObject::invokeMethod(&app, [&, failed, ended, r, s] { c.reset(Capture::make(true)), c->failed = failed, c->over = ended, c->ready = r, c->stale = s, c->start(w); }, Qt::QueuedConnection);
    };
    QElapsedTimer t;
    t.start(), c->start(w);
    int limit = argc > 3 ? atoi(argv[3]) * 1000 : 20000;
    while (!ready && !over && t.elapsed() < limit) wait(20);
    printf("INFO ready after %lld ms, screens: %s\n", (long long)t.elapsed(), screens().constData()), fflush(stdout);
    if (!ready) return say(false, "the desktop said yes", over ? "failed: " + why : "no answer"), 1;
    target.start(argv[0], {"target", argv[2]}), wait(1500);
    for (t.restart(); !ready && t.elapsed() < 3000;) wait(20);
    printf("INFO screens now: %s\n", screens().constData());
    if (!in.open(QIODevice::ReadOnly)) return 2;
    say(!!c->hands(), "there are hands");
    if (!c->hands()) return 1;
    struct { std::unique_ptr<Capture> &c; std::shared_ptr<control::Hands> operator->() const { return c->hands(); } } h{c}; // another one when the screens change
    Capture::Frame f;
    std::atomic<int> pointed{0}, shapes{0};
    std::mutex pl;
    Capture::Pointer last;
    std::vector<Capture::Pointer> trail;
    c->pointer_to([&](const Capture::Pointer &p) { std::lock_guard<std::mutex> g(pl); pointed++, shapes = p.shape, last = p, trail.push_back(p); });
    for (t.restart(); t.elapsed() < 3000 && !c->take(f, 0);) wait(10);
    say(f.p.w > 0, "a picture", QString("%1 x %2").arg(f.p.w).arg(f.p.h));
    if (argc > 5 && f.p.w) QImage(f.p.data, f.p.w, f.p.h, f.p.stride, f.p.rgb ? QImage::Format_RGBX8888 : QImage::Format_RGB32).save(argv[5]);
    news();
    for (int s = 0; s < c->screens().size(); s++) {
        if (s != c->screen()) {
            c->screen(s);
            for (t.restart(), f = {}; t.elapsed() < 3000 && !c->take(f, 0);) wait(1);
            say(f.p.w > 0, "another screen", QString("%1 x %2 after %3 ms").arg(f.p.w).arg(f.p.h).arg(t.elapsed())), wait(200);
        }
        h->at(.4, .4), wait(120), news(); // over the window: this one only enters it
        double worst = 0;
        int came = 0, on = -1;
        QString l;
        for (auto p : {QPointF(.25, .25), QPointF(.75, .25), QPointF(.5, .5), QPointF(.02, .97), QPointF(.985, .985)}) {
            h->at(p.x(), p.y()), wait(120);
            QStringList got = news().filter("move");
            if (got.isEmpty()) { l += QString(" (%1 %2: nothing)").arg(p.x()).arg(p.y()); continue; }
            QStringList a = got.last().split(' ');
            came++, on = a[1].toInt();
            double d = std::hypot(a[2].toDouble() - p.x(), a[3].toDouble() - p.y());
            worst = qMax(worst, d), l += QString(" (%1 %2 -> screen %3 %4 %5)").arg(p.x()).arg(p.y()).arg(a[1], a[2], a[3]);
        }
        say(came == 5 && worst < .004, qPrintable(QString("the mouse goes where it should on screen %1").arg(s + 1)), QString("worst %1, window %2:%3").arg(worst).arg(on).arg(l));
    }
    h->at(.5, .5), wait(150), news();
    h->by(40, -30), h->by(20, 0), wait(150);
    { QStringList a = news().filter("move"); say(!a.isEmpty(), "and by steps", a.isEmpty() ? QString() : a.last()); }
    for (int b = 0; b < 5; b++) h->button(b, true), wait(30), h->button(b, false), wait(30);
    wait(100);
    { QStringList a = news(), d = a.filter("down"), u = a.filter("up"); QString l; for (auto &x : d) l += " " + x.split(' ').last(); say(d.size() == 5 && u.size() == 5 && l == " 1 2 4 8 16", "five buttons", l); }
    h->wheel(0, 120), wait(80), h->wheel(0, 120), wait(80), h->wheel(0, -120), wait(80), h->wheel(120, 0), wait(150);
    { QStringList a = news().filter("wheel"); say(a.size() >= 4, "the wheel: two down, one up, one right", a.join(" | ")); }
    h->key(42, true, false), h->key(42, false, false), wait(150), news(); // where there was no keyboard at all, the first one only makes it known
    struct K { int code; bool shift, altgr; };
    QString keys;
    for (K k : {K{30, false, false}, {30, true, false}, {2, false, false}, {57, false, false}, {39, false, false}, {53, false, false}, {89, false, false}, {110, false, false}, {125, false, false}}) {
        if (k.shift) h->key(42, true, false);
        h->key(k.code, true, false), wait(40), h->key(k.code, false, false);
        if (k.shift) h->key(42, false, false);
        wait(60);
    }
    { QStringList a = news(); say(a.contains("press 30 a") && a.contains("press 30 A") && a.contains("release 30 a") && a.contains("press 2 1") && a.contains("press 110 -"), "the keys", a.filter("press").join(", ")); }
#ifndef Q_OS_WIN
    if (qgetenv("XDG_CURRENT_DESKTOP").contains("GNOME"))
#endif
        wait(700), h->key(125, true, false), h->key(125, false, false), wait(900); // the Start menu goes away, or the overview of GNOME, where two at once are something else
#ifdef Q_OS_WIN
    { // the ones with something of their own there
        news();
        QString l;
        for (int k : {28, 96, 69, 69, 119, 97, 100, 102, 111, 98, 86, 58, 58}) h->key(k, true, false), wait(40), h->key(k, false, false), wait(40), l += QString(" %1").arg(k);
        h->key(30, true, false), wait(30), h->key(30, true, true), wait(30), h->key(30, true, true), wait(30), h->key(30, false, false), wait(150);
        QStringList a = news(), d = a.filter("press");
        QString got;
        for (auto &x : d) got += " " + x.split(' ')[1];
        say(got == l + " 30", "Enter, Num Lock, Pause and the others in their place", got);
        // a Brazilian keyboard: its own keys, and what AltGr writes
        if (HKL br = LoadKeyboardLayoutW(L"00010416", KLF_ACTIVATE)) {
            PostMessageW(GetForegroundWindow(), WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(br)), wait(500), news();
            h->key(39, true, false), wait(30), h->key(39, false, false), wait(30), h->key(89, true, false), wait(30), h->key(89, false, false), wait(30);
            h->key(100, true, false), wait(30), h->key(16, true, false), wait(30), h->key(16, false, false), wait(30), h->key(100, false, false), wait(30);
            h->key(16, true, false), wait(30), h->key(16, false, false), wait(150);
            QStringList b = news().filter("press");
            say(b.contains("press 39 ç") && b.contains("press 89 /") && b.contains("press 16 /") && b.contains("press 16 q"), "a Brazilian keyboard, with AltGr", b.join(", "));
            PostMessageW(GetForegroundWindow(), WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(LoadKeyboardLayoutW(L"00000409", KLF_ACTIVATE))), wait(300), news();
        }
        // every point of the screen, near the edges and in the middle
        POINT q;
        int bad_ = 0;
        MONITORINFO i{};
        i.cbSize = sizeof i, h->at(.5, .5), wait(50), GetCursorPos(&q), GetMonitorInfoW(MonitorFromPoint(q, MONITOR_DEFAULTTONEAREST), &i);
        const RECT &r = i.rcMonitor;
        const int w_ = r.right - r.left, h_ = r.bottom - r.top;
        for (int x = 0; x < w_; x++) h->at(double(x) / (w_ - 1), double(x % h_) / (h_ - 1)), GetCursorPos(&q), bad_ += q.x != r.left + x || q.y != r.top + x % h_;
        say(!bad_, "every point of the screen", QString("%1 wrong of %2, from %3 %4").arg(bad_).arg(w_).arg(r.left).arg(r.top));
        h->at(.5, .5), wait(100), news();
        if (qEnvironmentVariableIsSet("CHANGES")) { // the owner moves the screens around meanwhile
            const int s = c->screen(), before = stale;
            printf("INFO change them now\n"), fflush(stdout);
            for (t.restart(); t.elapsed() < 15000 && !(stale > before && ready);) wait(20);
            const auto took = t.elapsed();
            wait(300), h->at(.25, .25), wait(200), GetCursorPos(&q), GetMonitorInfoW(MonitorFromPoint(q, MONITOR_DEFAULTTONEAREST), &i);
            const double x = double(q.x - i.rcMonitor.left) / (i.rcMonitor.right - i.rcMonitor.left), y = double(q.y - i.rcMonitor.top) / (i.rcMonitor.bottom - i.rcMonitor.top);
            for (t.restart(), f = {}; t.elapsed() < 3000 && !c->take(f, 0);) wait(10);
            say(stale > before && ready && c->screen() == s && std::abs(x - .25) < .002 && std::abs(y - .25) < .002 && f.p.w == i.rcMonitor.right - i.rcMonitor.left, "the screens changed: the same one goes on", QString("%1 ms, screen %2 of %3 at %4 %5, mouse %6 %7, picture %8").arg(took).arg(c->screen() + 1).arg(c->screens().size()).arg(i.rcMonitor.left).arg(i.rcMonitor.top).arg(x).arg(y).arg(f.p.w));
        }
    }
#endif
#ifndef Q_OS_WIN
    if (const QString how = qEnvironmentVariable("CHANGES"); !how.isEmpty()) { // what changes the screens, while the last one is seen
        const int before = stale, had = int(c->screens().size());
        const auto where = [&] { const QStringList a = news().filter("move"); return a.isEmpty() ? QStringList{"", "nowhere", "9", "9"} : a.last().split(' '); };
        news(), h->at(.6, .6), wait(200);
        const QString seen = where()[1]; // the window that is on this screen
        QProcess::startDetached("sh", {"-c", how});
        for (t.restart(); t.elapsed() < 9000 && !(stale > before && ready);) wait(5);
        const auto took = t.elapsed();
        if (!c->hands() || over) return say(false, "the screens changed: the same one goes on", over ? "it ended: " + why : "no answer"), 1;
        for (f = {}; t.elapsed() < 12000 && !c->take(f, 0);) wait(5);
        wait(700), news(), h->at(.4, .4), wait(200), news(), h->at(.25, .75), wait(300);
        const QStringList b = where();
        say(stale > before && ready && b[1] == seen && f.p.w && std::abs(b[2].toDouble() - .25) < .004 && std::abs(b[3].toDouble() - .75) < .004, "the screens changed: the same one goes on",
            QString("%1 ms, before %2 screens, now %3, on number %4, picture %5 x %6, mouse %7").arg(took).arg(had).arg(QString::fromUtf8(screens())).arg(c->screen() + 1).arg(f.p.w).arg(f.p.h).arg(b.join(' ')));
        c->pointer_to([&](const Capture::Pointer &p) { std::lock_guard<std::mutex> g(pl); pointed++, shapes = p.shape, last = p; });
    }
#endif
    {
        std::lock_guard<std::mutex> g(pl);
        say(last.apart && (pointed > 3 || !shapes), "the pointer goes apart", QString("%1 news, %2 shapes, at %3 %4, image %5 x %6").arg(pointed.load()).arg(shapes.load()).arg(last.x).arg(last.y).arg(last.image.width()).arg(last.image.height()));
        if (!last.image.isNull() && argc > 4) last.image.save(argv[4]);
    }
    say(!over, "nothing ended by itself", why);
    // how long from the order until the program there has it
    std::vector<double> took;
    for (int i = 0; i < 40; i++) {
        news();
        QElapsedTimer e;
        e.start(), h->at(.3 + i * .01, .4);
        bool got = false;
        while (!got && e.elapsed() < 300) { got = !news().filter("move").isEmpty(); if (!got) QThread::usleep(200); }
        if (got) took.push_back(double(e.nsecsElapsed()) / 1e6);
    }
    std::sort(took.begin(), took.end());
    if (!took.empty()) printf("INFO from the order to the program: middle %.2f ms, worst %.2f ms, %zu of 40\n", took[took.size() / 2], took.back(), took.size());
    // and until the picture for the friend shows what the program did with it
    took.clear();
    for (int i = 0; i < 40; i++) {
        const double x = i & 1 ? .2 : .8;
        QElapsedTimer e;
        bool got = false;
        e.start(), h->at(x, .6);
        while (!got && e.elapsed() < 500) if (c->take(f, 5)) {
            const size_t at = size_t(int(.6 * f.p.h) - 8) * size_t(f.p.stride) + size_t(int(x * f.p.w) - 8) * 4; // beside the pointer, in case it is there
            const uint8_t *q = f.data.data() + at;
            got = at + 4 <= f.data.size() && q[f.p.rgb ? 0 : 2] > 200 && q[1] > 200 && q[f.p.rgb ? 2 : 0] < 80;
        }
        if (got) took.push_back(double(e.nsecsElapsed()) / 1e6);
        wait(31 + i % 5 * 7);
    }
    std::sort(took.begin(), took.end());
    say(took.size() == 40, "each movement is seen in the picture", took.empty() ? QString() : QString("after %1 ms in the middle, %2 at worst").arg(took[took.size() / 2], 0, 'f', 1).arg(took.back(), 0, 'f', 1));
    c.reset(), wait(300);
    return bad != 0;
}
