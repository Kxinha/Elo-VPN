// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The screen from one PC to the other: t_screen SOCKET ROLE FOLDER. "ana" shows
// a made up screen that carries the time in black and white blocks, "bob"
// watches it and reads how late it is. Each one runs in the network of its own
// PC. The sound goes through the callbacks of the devices, without any device.
#define ELO_TEST
#include "../src/window.cpp"
#ifdef Q_OS_WIN // where Qt is built without its part for tests
namespace QTest {
inline void qWait(int ms) { QEventLoop l; QTimer::singleShot(ms, &l, &QEventLoop::quit), l.exec(); }
inline void keyClick(QWidget *w, Qt::Key k) { for (auto t : {QEvent::KeyPress, QEvent::KeyRelease}) { QKeyEvent e(t, k, {}); QCoreApplication::sendEvent(w, &e); } }
}
#else
#include <QtTest>
#endif
#include <cstdio>
static int bad;
static void ok(const char *n, bool v, const QString &x = {}) { bad += !v; printf("%s screen: %s%s\n", v ? "PASS" : "FAIL", n, x.isEmpty() ? "" : ("  " + x).toUtf8().constData()), fflush(stdout); }
#define OK(n, v, ...) do { bool v_ = (v); ok(n, v_, ##__VA_ARGS__); } while (0)
static bool until(std::function<bool()> f, int ms = 8000)
{
    QElapsedTimer t;
    for (t.start(); t.elapsed() < ms;) {
        if (f()) return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10), QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete), QThread::msleep(1);
    }
    return f();
}
static int made_w = 1920, made_h = 1080;
static QColor made_of(30, 60, 90);
static std::atomic<bool> frozen{false};
static std::atomic<int> alive{0};
static bool no_thanks = false; // the person closes the question of the desktop
class Made;
static Made *last;
class Made : public Capture {
    std::thread t;
    std::atomic<bool> stop{false};
public:
    std::atomic<int> fps{30};
    Made() { alive++, last = this; }
    ~Made() override { stop = true; if (t.joinable()) t.join(); alive--; }
    void speed(int n) override { fps = n; }
    void start(const Want &w) override
    {
        fps = w.fps;
        if (no_thanks) return void(QMetaObject::invokeMethod(qApp, [this] { failed({}); }, Qt::QueuedConnection));
        t = std::thread([this, w, made_w = made_w, made_h = made_h, made_of = made_of] {
            QImage i(made_w, made_h, QImage::Format_RGB32);
            QPainter g(&i);
            QImage world; // FAST: as costly as a game, a rough ground that moves all the time
            if (qEnvironmentVariableIsSet("FAST")) {
                world = QImage(made_w * 2, made_h * 2, QImage::Format_RGB32);
                std::vector<int> seed(64 * 64);
                QRandomGenerator r(1);
                for (int &x : seed) x = int(r.bounded(256));
                for (int y = 0; y < world.height(); y++) for (int x = 0; x < world.width(); x++) {
                    int v = 0;
                    for (int s = 6, k = 1; s > 1; s--, k++) v += seed[size_t((y >> s) % 64 * 64 + (x >> s) % 64)] >> k;
                    v = qMin(255, v + int(r.bounded(9)));
                    world.setPixel(x, y, qRgb(v * 3 / 4, v, v / 2));
                }
            }
            qint64 due = ticks() * 1000;
            for (int n = 0; !stop; n++) {
                qint64 now = ticks();
                if (!frozen) {
                    if (world.isNull()) g.fillRect(i.rect(), made_of);
                    else g.drawImage(0, 0, world, int(made_w / 2 * (1 + std::sin(n * .011))), int(made_h / 2 * (1 + std::cos(n * .0075))), made_w, made_h);
                    for (int k = 0; k < 40; k++) g.fillRect((k * 97 + n * 7) % made_w, 200 + (k * 53) % (made_h - 260), 60, 40, QColor::fromHsv(k * 9, 200, 220));
                    for (int b = 0; b < 32; b++) g.fillRect(b * made_w / 32, 0, made_w / 32, made_h / 10, (quint32(now) >> b) & 1 ? Qt::white : Qt::black);
                    put(i.constBits(), i.width(), i.height(), int(i.bytesPerLine()), false);
                }
                if (!n) QMetaObject::invokeMethod(qApp, [this] { ready(false); }, Qt::QueuedConnection);
                due += 1000000 / fps;
                if (auto left = due - ticks() * 1000; left > 0) QThread::usleep(ulong(left));
            }
        });
    }
};
// its sound: another note for each thing that one can listen to
class Tone : public Hearing {
    std::atomic<bool> stop{false};
    std::atomic<double> hz{0};
    std::thread t;
public:
    static inline QString asked;
    Tone() : t([this] {
        int16_t pcm[960];
        double at = 0;
        for (qint64 begin = ticks(), n = 0; !stop; QThread::msleep(3)) for (; n < (ticks() - begin) / 10; n++) {
            for (int k = 0; k < 480; k++, at += hz * 2 * M_PI / 48000) pcm[k * 2] = pcm[k * 2 + 1] = int16_t(8000 * std::sin(at));
            if (hz > 0) out(pcm, 480);
        }
    }) {}
    ~Tone() override { stop = true, t.join(); }
    bool hear(const QString &what, quintptr, QString *why) override
    {
        if (what == "nowhere") return *why = "not this one", false;
        return asked = what, hz = what.isEmpty() ? 0 : what == "Firefox" ? 700 : 450, true;
    }
};
Hearing *Hearing::make() { return new Tone; }
std::vector<Hearing::Program> Hearing::programs() { return {{"Firefox", "Firefox"}}; }
static double note(const std::vector<int16_t> &p, double hz) // of two channels at 48 kHz
{
    double a = 0, b = 0;
    for (size_t k = 0; k < p.size() / 2; k++) a += p[k * 2] * std::cos(double(k) * hz * 2 * M_PI / 48000), b += p[k * 2] * std::sin(double(k) * hz * 2 * M_PI / 48000);
    return p.empty() ? 0 : 4 * std::sqrt(a * a + b * b) / double(p.size());
}
static std::function<Capture *()> made_far; // t_remote.cpp has one of its own
Capture *Capture::make(bool away) { return away && made_far ? made_far() : new Made; }
bool Capture::possible(QString *) { return true; }
static QString question; // of the desktop, before somebody uses this PC
static bool marked = false; // and it remembers which screens the person marked
QString Capture::asks() { return question; }
bool Capture::chosen(bool again) { return marked && (again ? marked = false, question = "The desktop asks too.", true : true); }
std::vector<Capture::Target> Capture::targets() { return {}; }

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    bool ana = !strcmp(argv[2], "ana"), narrow = qEnvironmentVariableIsSet("NARROW"), quick_ = qEnvironmentVariableIsSet("FAST");
    QStandardPaths::setTestModeEnabled(true), qputenv("ELO_SOCK", argv[1]);
    look::dress(app);
    Window w;
    w.show();
    Chats &c = *w.chats;
    auto peer = [&] { return w.s->now["peers"].toArray().at(0).toObject(); };
    if (!until([&] { return peer()["screen"].toBool(); }, 20000)) return ok("the friend can watch", false), 1;
    QString id = peer()["id"].toString();
    c.show(id);
    QPointer<ChatWindow> k = c.windows[id];
    auto last_one = [&](bool mine) { ItemP r; for (const ItemP &i : c.all[id]) if (!i->screen.isEmpty() && i->mine == mine) r = i; return r; };
    auto item = [&] { return last_one(ana); }; // the one that goes from Ana to Bob
    auto is = [&](const char *st) { ItemP i = item(); return i && i->state == st; };
    auto say = [&](const QString &t) { w.s->send("say " + id + " " + t); };
    auto said = [&](const QString &t) { for (const ItemP &i : c.all[id]) if (!i->mine && i->text == t) return true; return false; };
    auto shot = [&](QWidget *x, const char *n) { if (qEnvironmentVariableIsSet("ELO_SCREEN_SHOT")) x->grab().save(qEnvironmentVariable("ELO_SCREEN_SHOT") + "/" + n + ".png"); };
    Capture::Want want;
    const int speed = !quick_ ? 30 : qEnvironmentVariableIntValue("FAST") > 1 ? qEnvironmentVariableIntValue("FAST") : 120; // FAST=1 is 120
    const QByteArray speeds = QByteArray::number(speed);
    want.fps = speed, want.sound = "*";
    if (ana && quick_) { // 1080p, for as long as the friend measures
        c.share(id, want, 1080);
        OK("offered at " + speeds + " fps", until([&] { return is("wait"); }));
        OK("live", until([&] { return is("going") && c.mine && c.mine->job->kbit > 0; }, 15000));
        until([&] { return said("measured"); }, 40000);
        int fps = c.mine ? c.mine->job->rate.load() : 0;
        OK(speeds + " pictures a second go out", fps >= speed * 9 / 10, QString("%1 fps, %2 kbit/s, %3 x %4").arg(fps).arg(c.mine ? c.mine->job->kbit.load() : 0).arg(c.mine ? c.mine->job->w.load() : 0).arg(c.mine ? c.mine->job->h.load() : 0));
        k->live->findChild<QPushButton *>("halt")->click(), until([&] { return !alive; });
        return bad;
    }
    if (ana) {
        auto start = [&](int h = 1080) { c.share(id, want, h); return until([&] { return is("wait"); }) && c.mine; };
        k->screen_->click();
        ShareDialog *d = nullptr;
        for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ShareDialog *>(x)) d = y;
        OK("the button asks what to share", d && d->isVisible() && d->sound->findText("Firefox", Qt::MatchContains) > 0);
        auto names = [](Pick *p) { QStringList l; for (auto *b : p->g->buttons()) l << b->text(); return l.join(", "); };
        OK("sizes and speeds", d && names(d->size) == "720p, 1080p, Native" && names(d->speed) == "15 fps, 30 fps, 60 fps, 120 fps", d ? names(d->size) + "; " + names(d->speed) : QString());
        OK("1080p at 30 fps at first", d && d->size->g->checkedId() == 1 && d->speed->g->checkedId() == 1);
        OK("full at first, and it says how much", d && names(d->take) == "Light, Balanced, Full" && d->take->g->checkedId() == Full && d->cost->text().contains("9.8 Mbit/s"), d ? d->cost->text() : QString());
        if (d) { // each one reaches the capture, and stays for the next time
            auto real = d->go;
            QList<int> asked;
            bool stays = true;
            for (int i : {0, 2, 3, 1}) {
                ShareDialog one(k, "Bob");
                one.go = [&](Capture::Want w, int, bool) { asked << w.fps; };
                one.speed->g->button(i)->click(), one.yes->click();
                ShareDialog two(k, "Bob");
                stays = stays && two.speed->g->checkedId() == i;
            }
            OK("what is chosen is what is asked for", asked == QList<int>({15, 60, 120, 30}) && stays);
            ShareDialog::file().remove("screen/fps"), ShareDialog::file().setValue("screen/speed", 1);
            OK("the choice from before 0.11.0 is kept", ShareDialog(k, "Bob").speed->g->checkedId() == 2);
            ShareDialog::file().remove("screen/speed");
        }
        if (d) shot(d, "share"), d->yes->click();
        OK("offered", until([&] { return is("wait"); }) && item()->mine && item()->screen == "screen sound");
        OK("nothing goes out before the yes", c.sharing() < 0 && !item()->job && k->live->isVisible());
        shot(k, "waiting");
        OK("live", until([&] { return is("going") && c.mine && c.mine->job->kbit > 0; }, 15000));
        OK("the main window says so", w.findChild<QPushButton *>("sharing")->isVisible() && c.busy() && k->screen_->toolTip() == "Change what you share", k->screen_->toolTip());
        QTest::qWait(1200), shot(k, "live"), shot(&w, "main");
        if (narrow) {
            until([&] { return said("measured"); }, 40000);
            printf("INFO screen: %d kbit/s, %d fps, %d x %d\n", c.mine ? c.mine->job->kbit.load() : 0, c.mine ? c.mine->job->rate.load() : 0, c.mine ? c.mine->job->w.load() : 0, c.mine ? c.mine->job->h.load() : 0);
            k->live->findChild<QPushButton *>("halt")->click(), until([&] { return !alive; });
            return bad;
        }
        OK("the friend closes the window", until([&] { return is("done") || is("cancelled"); }, 25000), item()->state);
        OK("and nothing is captured any more", until([&] { return !alive; }) && !c.mine && !k->live->isVisible());
        made_w = 1080, made_h = 1920, want.sound = "", start(720);
        auto goes_out = [&](int x, int y) { return until([&] { return c.mine && c.mine->job->w == x && c.mine->job->h == y; }); };
        auto size_now = [&] { return c.mine ? QString("%1 x %2, %3 captures").arg(c.mine->job->w.load()).arg(c.mine->job->h.load()).arg(alive.load()) : QString("nothing goes out"); };
        OK("an upright screen", until([&] { return is("going"); }, 15000) && goes_out(720, 1280), size_now());
        // everything changes while it goes on
        const QString key = c.mine ? c.mine->key : QString();
        QTest::qWait(700), k->live->findChild<QPushButton *>("tune")->click();
        d = nullptr;
        until([&] { for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ShareDialog *>(x); y && y->isVisible()) d = y; return !!d; }, 3000);
        OK("Change shows how it goes out now", d && d->live && d->size->g->checkedId() == 0 && d->speed->g->checkedId() == 1 && d->sound->currentData().toString().isEmpty());
        if (!d || !c.mine) return 1;
        shot(d, "change"), d->size->g->button(1)->click();
        OK("1080p at once", c.mine->job->height == 1080 && goes_out(1080, 1920), size_now());
        d->speed->g->button(2)->click();
        OK("60 fps at once", c.mine->job->fps == 60 && last->fps == 60 && until([&] { return c.mine && c.mine->job->rate >= 45; }), QString::number(c.mine->job->rate));
        OK("the connection too, and the next time it is the same", d->take->g->checkedId() == Full && c.mine->job->share == Full && (d->take->g->button(Balanced)->click(), c.mine->job->share == Balanced) && ShareDialog::budget().take == Balanced && d->cost->text().contains("Leaves room") && is("going"), d->cost->text());
        d->take->g->button(Full)->click();
        auto most = [&](int m) { d->limit->setCurrentIndex(d->limit->findData(m)), emit d->limit->activated(d->limit->currentIndex()); };
        most(5);
        OK("a limit for the upload, at once and for the next time", c.mine->job->limit == 5000 && ShareDialog::budget().limit == 5000 && d->cost->text().contains("5 Mbit/s") && is("going"), d->cost->text());
        most(0);
        OK("and none again", !c.mine->job->limit && !ShareDialog::budget().limit && c.mine->job->share == Full);
        auto listen_to = [&](const QString &what) { d->sound->setCurrentIndex(d->sound->findData(what)), emit d->sound->activated(d->sound->currentIndex()); return Tone::asked; };
        until([&] { return said("no sound"); }, 10000);
        OK("a program as the sound", listen_to("Firefox") == "Firefox" && until([&] { return said("firefox"); }, 10000));
        OK("the whole PC", listen_to("!talk") == "!talk" && until([&] { return said("pc"); }, 10000));
        c.change([&] { auto w_ = c.mine->want; w_.sound = "nowhere"; return w_; }(), 1080, false);
        OK("one that cannot be heard: the one before stays", c.mine && c.mine->want.sound == "!talk" && Tone::asked == "!talk" && k->toast->isVisible(), k->toast->text());
        Made *was = last;
        made_w = 1280, made_h = 800, made_of = QColor(90, 40, 30), d->yes->click();
        OK("another screen in its place", until([&] { return c.mine && c.mine->from.get() == last && last != was; }) && goes_out(1280, 800) && until([&] { return alive == 1; }), size_now());
        OK("still the same one for the friend", is("going") && c.mine->key == key && until([&] { return said("other"); }, 10000));
        no_thanks = true, c.ask_change(k), d = nullptr;
        until([&] { for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ShareDialog *>(x); y && y->isVisible()) d = y; return !!d; }, 3000);
        if (d) d->yes->click();
        QTest::qWait(300), no_thanks = false;
        OK("asked for another and changed my mind: it goes on", c.mine && !c.mine->next && until([&] { return alive == 1; }) && is("going"), size_now());
        c.ask_change(k), QTest::qWait(150), d = nullptr;
        for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ShareDialog *>(x); y && y->isVisible()) d = y;
        QPointer<ShareDialog> open_ = d;
        want.sound = "*";
        k->live->findChild<QPushButton *>("halt")->click();
        OK("the question goes when it ends", until([&] { return !open_ || !open_->isVisible(); }));
        OK("stopped here: at once", !c.mine && until([&] { return !alive; }, 2500));
        made_of = QColor(30, 60, 90);
        OK("the friend saw it end", until([&] { return said("ended"); }));
        made_w = 1920, made_h = 1080, start(), say("no");
        OK("refused", until([&] { return is("refused"); }) && !c.mine && until([&] { return !alive; }));
        start(), last->over();
        OK("the window that was shown closes", until([&] { return is("cancelled"); }) && !c.mine);
        start(), say("yes");
        OK("again", until([&] { return is("going"); }));
        // now Bob shows his too: both in the window of the chat
        OK("the friend offers a screen back", until([&] { return last_one(false) && last_one(false)->state == "wait"; }, 15000));
        OK("only mine goes out: the chat alone", k->stage->isHidden() && k->live->isVisible() && k->width() < Room::Beside);
        if (auto *b = dynamic_cast<FileBubble *>(k->shown.value(last_one(false)->key))) b->yes->click();
        auto *v = k->stage->first<ScreenView>();
        auto has = [](const std::shared_ptr<ScreenJob> &j) { std::lock_guard<std::mutex> g(j->lock); return !j->image.isNull(); };
        OK("it opens in the same window", v && v->window() == k && k->stage->isVisible() && !v->isWindow());
        OK("his picture and mine, side by side", until([&] { auto *m = k->stage->first<MyScreen>(); return m && v && has(v->j) && has(m->j); }, 15000) && k->stage->tiles.size() == 2 && !k->live->isVisible());
        QTest::qWait(400), shot(k, "both");
        OK("the friend saw both", until([&] { return said("both"); }, 15000));
        if (v) v->leave->click();
        OK("closed: the chat alone again, and mine goes on", until([&] { return k->stage->isHidden(); }) && k->live->isVisible() && is("going") && until([&] { return last_one(false)->state != "going"; }));
        QTest::qWait(700), k->close(), w.close(), QTest::qWait(150);
        OK("goes on without a window", c.mine && c.busy() && is("going"));
        c.show(id), k = c.windows[id];
        OK("and the chat still shows it", k->live->isVisible());
        say("off");
        OK("the friend disconnects", until([&] { return !c.mine && !is("going"); }, 25000), item()->state);
        OK("nothing is left", until([&] { return !alive; }));
        return bad;
    }
    // bob
    auto view = [&]() -> ScreenView * { return k ? k->stage->first<ScreenView>() : nullptr; };
    auto alone = [&] { k->fills(view()), QTest::qWait(100); };
    auto press = [&](bool yes) { auto *b = dynamic_cast<FileBubble *>(k->shown.value(item()->key)); if (b) (yes ? b->yes : b->no)->click(); return !!b; };
    auto age = [&]() -> qint64 { // how old the picture on the screen is, from its blocks
        auto *v = view();
        if (!v) return -1;
        std::lock_guard<std::mutex> g(v->j->lock);
        const QImage &i = v->j->image;
        if (i.isNull()) return -1;
        quint32 t = 0;
        for (int b = 0; b < 32; b++) if (qGray(i.pixel((2 * b + 1) * i.width() / 64, i.height() / 20)) > 128) t |= 1u << b;
        return qint64(qint32(quint32(ticks()) - t));
    };
    if (!until([&] { return is("wait"); }, 20000)) return ok("the offer arrives", false), 1;
    OK("the offer arrives", !item()->mine && item()->screen == "screen sound");
    shot(k, "offer"), QTest::qWait(400), press(true);
    OK("the picture arrives", until([&] { return age() >= 0 && age() < 3000; }, 15000), QString("%1 ms late").arg(age()));
    auto measure = [&](int ms) {
        QList<qint64> l;
        QElapsedTimer t;
        for (t.start(); t.elapsed() < ms;) { QCoreApplication::processEvents(QEventLoop::AllEvents, 5), QThread::msleep(8); if (qint64 a = age(); a >= 0) l << a; }
        std::sort(l.begin(), l.end());
        return l;
    };
    if (quick_) {
        alone(), measure(9000); // the picture gets better step by step
        auto l = measure(3000);
        int fps = view() ? view()->j->rate.load() : 0;
        OK(speeds + " pictures a second arrive", fps >= speed * 9 / 10, QString("%1 fps").arg(fps));
        OK("and in time", l.size() > 50 && l[l.size() / 2] < 80, l.isEmpty() ? QString() : QString("half under %1 ms, 9 of 10 under %2 ms").arg(l[l.size() / 2]).arg(l[l.size() * 9 / 10]));
        say("measured"), until([&] { return !view(); }, 8000);
        return bad;
    }
    if (narrow) {
        measure(4000);
        auto l = measure(12000);
        OK("a slow connection does not get later and later", l.size() > 100 && l[l.size() * 9 / 10] < 900, l.isEmpty() ? QString() : QString("half under %1 ms, 9 of 10 under %2 ms, %3 fps").arg(l[l.size() / 2]).arg(l[l.size() * 9 / 10]).arg(view() ? view()->j->rate.load() : 0));
        say("measured"), until([&] { return !view(); }, 8000);
        return bad;
    }
    auto l = measure(3000);
    OK("it is live", l.size() > 50 && l[l.size() / 2] < 150, l.isEmpty() ? QString() : QString("half under %1 ms, 9 of 10 under %2 ms, %3 fps").arg(l[l.size() / 2]).arg(l[l.size() * 9 / 10]).arg(view()->j->rate.load()));
    double loud = 0;
    int zero = 0;
    int16_t pcm[960];
    for (int i = 0; i < 100; i++) { view()->j->sound.fill(pcm, 480), QTest::qWait(10); if (i > 30) for (int16_t s : pcm) loud += double(s) * s, zero += !s; }
    loud = std::sqrt(loud / (69 * 960));
    OK("with its sound", loud > 3500 && loud < 6500, QString("%1, %2 empty").arg(loud).arg(zero));
    OK("inside the window of the chat, with the chat beside it", view()->window() == k && k->stage->isVisible() && k->pen->isVisible() && k->width() >= Room::Beside && k->side->x() > k->stage->x());
    OK("and a place for my own", k->stage->first<Invited>() && k->stage->large() == view());
    k->words->click(), QCoreApplication::processEvents();
    OK("the chat can go away", !k->side->isVisible() && view()->isVisible());
    k->words->click(), k->resize(400, 700), QCoreApplication::processEvents();
    OK("a narrow window: the screen above the chat", k->side->isVisible() && k->side->y() > k->stage->y() && view()->width() > 300);
    OK("the picture comes in the size of its place", until([&] { std::lock_guard<std::mutex> g(view()->j->lock); return std::abs(view()->j->image.width() - view()->width()) < 3; }), QString::number(view()->width()));
    alone();
    OK("alone on the whole screen", k->isFullScreen() && view()->size() == QSize(1920, 1080) && !k->side->isVisible() && !k->top->isVisible(), QString("%1 x %2 in %3 x %4").arg(view()->width()).arg(view()->height()).arg(k->width()).arg(k->height()));
    OK("as large as the window", until([&] { std::lock_guard<std::mutex> g(view()->j->lock); return view()->j->image.size() == QSize(1920, 1080); }));
    QTest::keyClick(k, Qt::Key_Escape), QTest::qWait(150), shot(k, "view");
    OK("and back", !k->isFullScreen() && k->side->isVisible() && k->isVisible());
    view()->speaker->click();
    OK("muted", !view()->j->sound.volume);
    view()->leave->click();
    OK("closing it ends it", until([&] { return !view() && !item()->open(); }), item()->state);
    if (!until([&] { return is("wait"); }, 15000)) return ok("the second offer", false), 1;
    OK("this one without sound", item()->screen == "screen"); press(true);
    until([&] { return age() >= 0; });
    QPointer<ScreenView> same = view();
    auto size = [&](int x, int y) { return until([&] { return view() && view()->j->w == x && view()->j->h == y; }, 12000); };
    auto size_now = [&] { return view() ? QString("%1 x %2").arg(view()->j->w.load()).arg(view()->j->h.load()) : QString("nothing"); };
    auto hears = [&](double hz) { // half a second of what comes out
        std::vector<int16_t> p(48000), piece(960);
        if (!view()) return false;
        for (size_t n = 0; n < p.size(); n += 960) view()->j->sound.fill(p.data() + n, 480), QTest::qWait(10);
        return hz > 0 ? note(p, hz) > 3000 : std::all_of(p.begin(), p.end(), [](int16_t x) { return !x; });
    };
    OK("the picture gets larger while I watch", size(1080, 1920), size_now());
    OK("no sound yet, and nothing to turn down", hears(0) && view()->speaker->isHidden()); say("no sound");
    OK("then what Firefox plays, with a volume", until([&] { return hears(700); }, 10000) && view()->sound && !view()->speaker->isHidden()); say("firefox");
    OK("then the whole PC", until([&] { return hears(450); }, 10000)); say("pc");
    OK("another screen, in the same place", size(1280, 800) && until([&] { return age() >= 0 && age() < 1000; }) && same && same == view() && item()->state == "going", size_now());
    { std::lock_guard<std::mutex> g(view()->j->lock); QColor q = view()->j->image.pixelColor(view()->j->image.width() / 2, view()->j->image.height() * 14 / 100); OK("and really the other one", q.red() > 60 && q.blue() < 60, q.name()); }
    shot(k, "changed"), say("other");
    OK("ends here when it stops there", until([&] { return !view(); }, 25000));
    say("ended");
    until([&] { return said("no") && is("wait"); });
    press(false);
    until([&] { return said("yes") && is("wait"); }, 15000);
    press(true);
    OK("watching once more", until([&] { return age() >= 0; }));
    k->stage->first<Invited>()->pressed();
    ShareDialog *d = nullptr;
    until([&] { for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ShareDialog *>(x)) d = y; return !!d; }, 3000);
    OK("my own beside it: asks what to share", !!d);
    bool waits = false; // the friend may be quick
    auto h = QObject::connect(w.s, &Service::changed, [&] { waits |= c.mine && c.sharing() < 0; });
    if (d) d->yes->click();
    OK("mine is there, waiting for the friend", until([&] { return k->stage->first<MyScreen>() && !k->stage->first<Invited>(); }) && waits);
    QObject::disconnect(h);
    OK("both at the same time", until([&] { ItemP i = last_one(true); return i && i->state == "going" && c.mine && c.mine->job->kbit > 0 && age() >= 0; }, 15000) && !k->stage->large());
    QTest::qWait(1200), shot(k, "both"), say("both");
    OK("the friend closes mine, his goes on", until([&] { return !c.mine && k->stage->first<Invited>() && !k->stage->first<MyScreen>(); }, 15000) && view() && !view()->ended);
    until([&] { return said("off"); }, 15000), w.order("off");
    OK("the window closes when the connection is gone", until([&] { return !view(); }, 20000));
    return bad;
}
