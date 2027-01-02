// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PC of a friend, used from the other one: t_remote SOCKET ROLE FOLDER.
// "ana" has a made up desktop that writes down what the hands of the friend do,
// "bob" uses it and reads that. Each one runs in the network of its own PC.
#ifndef _WIN32
#include <dlfcn.h>
#endif
#define main t_screen_main
#include "t_screen.cpp"
#undef main
static QString diary; // what happened to the desktop of Ana, one thing in each line
static void wrote(const QString &s)
{
    static std::mutex lock;
    std::lock_guard<std::mutex> g(lock);
    QFile f(diary);
    if (f.open(QIODevice::Append)) f.write(s.toUtf8() + '\n');
}
static std::atomic<int> mark_x{0}, mark_y{0};
struct Recorder : control::Hands {
    void at(double x, double y) override { mark_x = int(x * 10000), mark_y = int(y * 10000), wrote(QString("at %1 %2").arg(x, 0, 'f', 3).arg(y, 0, 'f', 3)); }
    void by(int x, int y) override { wrote(QString("by %1 %2").arg(x).arg(y)); }
    void button(int n, bool on) override { wrote(QString("button %1 %2").arg(n).arg(on)); }
    void wheel(int x, int y) override { wrote(QString("wheel %1 %2").arg(x).arg(y)); }
    void key(int code, bool on, bool again) override { wrote(QString("key %1 %2%3").arg(code).arg(on).arg(again ? " again" : "")); }
};
class Desk;
static Desk *desk;
static bool refuses = false; // the person says no to the question of the desktop
static bool only_shows = false; // a desktop where no program may move the mouse
static bool asks_again = false; // the next one waits for the person
static std::function<void()> yes;
static const QList<QSize> three_screens = {{1600, 900}, {900, 1600}, {1600, 900}}; // the one in the middle stands upright
static QList<QSize> has = three_screens;
class Desk : public Capture {
    std::thread t;
    std::atomic<bool> stop{false};
    std::atomic<int> fps{60}, now{0};
    std::shared_ptr<control::Hands> h = std::make_shared<Recorder>();
    const QList<QSize> all = has;
public:
    Want asked;
    Desk() { alive++, desk = this; }
    ~Desk() override { stop = true; if (t.joinable()) t.join(); alive--; if (desk == this) desk = nullptr; }
    void speed(int n) override { fps = n, wrote(QString("speed %1").arg(n)); }
    std::shared_ptr<control::Hands> hands() override { return only_shows ? nullptr : h; }
    QList<QSize> screens() override { return all; }
    int screen() override { return now; }
    void screen(int n) override { if (n >= 0 && n < all.size()) now = n, none_yet(), wrote(QString("screen %1").arg(n)); }
    void pointer(std::function<void(Pointer &)> f) { point(f); }
    void start(const Want &w) override
    {
        asked = w;
        if (refuses) return void(QMetaObject::invokeMethod(qApp, [this] { failed("The desktop said no"); }, Qt::QueuedConnection));
        if (std::exchange(asks_again, false)) return void(yes = [this, w] { start(w); });
        QImage arrow(24, 24, QImage::Format_ARGB32);
        arrow.fill(Qt::transparent);
        for (int i = 0; i < 20; i++) for (int k = 0; k <= i / 2; k++) arrow.setPixelColor(2 + k, 2 + i, Qt::white);
        point([&](Pointer &p) { p.apart = p.seen = true, p.x = p.y = .5, p.shape = 1, p.image = arrow, p.hot = QPoint(2, 2); });
        t = std::thread([this] {
            qint64 due = ticks() * 1000;
            QImage i;
            for (int n = 0; !stop; n++) {
                const quint32 at = quint32(ticks());
                const int k = now;
                if (i.size() != all[k]) i = QImage(all[k], QImage::Format_RGB32);
                QPainter g(&i);
                g.fillRect(i.rect(), k == 2 ? QColor(20, 40, 110) : k ? QColor(20, 90, 40) : QColor(90, 30, 60));
                for (int b = 0; b < 32; b++) g.fillRect(b * i.width() / 32, 0, i.width() / 32 + 1, i.height() / 15, (at >> b) & 1 ? Qt::white : Qt::black);
                g.fillRect(int(mark_x / 10000. * i.width()) - 20, int(mark_y / 10000. * i.height()) - 20, 40, 40, Qt::yellow); // what a program does when the mouse moves
                g.fillRect((n * 11) % (i.width() - 100), i.height() - 100, 80, 40, Qt::cyan);
                put(i.constBits(), i.width(), i.height(), int(i.bytesPerLine()), false);
                if (!n) QMetaObject::invokeMethod(qApp, [this] { if (!stop) ready(false); }, Qt::QueuedConnection);
                due += 1000000 / fps;
                if (auto left = due - ticks() * 1000; left > 0) QThread::usleep(ulong(left));
            }
        });
    }
};
// the controllers and what holds the mouse, without any
#ifndef REAL_GRIP
static bool can_pads = true;
struct FakePadsOut : control::PadsOut {
    Shake shake;
    bool set(int n, const control::PadState &p) override
    {
        wrote(QString("pad %1 %2 %3 %4 %5 %6").arg(n).arg(p.on).arg(p.buttons, 4, 16, QChar('0')).arg(p.lt).arg(p.lx).arg(p.ry));
        if (p.buttons & control::PadState::A) shake(n, 200, 90);
        return true;
    }
};
control::PadsOut *control::PadsOut::make(Shake f) { auto *p = new FakePadsOut; p->shake = std::move(f); return p; }
bool control::PadsOut::possible() { return can_pads; }
struct FakePadsIn : control::PadsIn {
    News news;
    static inline FakePadsIn *now;
    static inline std::atomic<int> shook{0};
    ~FakePadsIn() override { now = nullptr; }
    void shake(int n, uint8_t strong, uint8_t weak) override { shook = n << 16 | strong << 8 | weak; }
};
control::PadsIn *control::PadsIn::make(News f) { auto *p = FakePadsIn::now = new FakePadsIn; p->news = std::move(f); return p; }
// whoever sits at the PC of Ana, from a thread of its own as the real one
struct FakeOwner : control::Owner {
    Did did;
    static inline FakeOwner *now;
    static inline bool blind = false;
    ~FakeOwner() override { now = nullptr; }
    bool sees() const override { return !blind; }
    static void does(bool alarm) { std::thread([alarm] { if (now) now->did(alarm); }).join(); }
};
control::Owner *control::Owner::make(Did f) { auto *o = FakeOwner::now = new FakeOwner; o->did = std::move(f); return o; }
bool control::Owner::possible() { return true; }
struct FakeGrip : control::Grip {
    static inline FakeGrip *now;
    static inline bool holds = false, locked = false;
    FakeGrip() { now = this; }
    ~FakeGrip() override { now = nullptr, holds = locked = false; }
    void keys(bool on) override { holds = on; }
    bool lock(bool on) override { return locked = on, true; }
};
control::Grip *control::Grip::make(QWindow *) { return new FakeGrip; }
// t_remote rights: what only Windows has, so no PC of the lab, with a made up
// service and what both do in this one process. A friend asks for the PC also as
// administrator, Windows asks the person, and the sign over everything, which the
// friend sees in the picture and may press.
static int rights(QApplication &app)
{
    QTemporaryDir folder;
    const QString sock = folder.filePath("s"), id = "a1b2c3d4";
    QStringList sent;           // what the window told the service
    QProcess service;
    QObject::connect(&service, &QProcess::readyReadStandardOutput, &app, [&] { while (service.canReadLine()) sent << QString::fromUtf8(service.readLine()).trimmed(); });
    service.start("python3", {"tests/fake_service.py", sock, "full"});
    OK("a made up service", until([&] { return QFile::exists(sock); }));
    QStandardPaths::setTestModeEnabled(true), qputenv("ELO_SOCK", sock.toUtf8());
    diary = folder.filePath("diary"), made_far = [] { return new Desk; };
    look::dress(app), app.setQuitOnLastWindowClosed(false);
    remote::file().clear(), remote::has_admin = true;
    QString asked;              // what Windows asks the person about, and the answer
    std::function<void(bool)> windows;
    remote::as_admin = [&](QWidget *over, const QString &what, std::function<void(bool)> done) { asked = what, windows = [o = QPointer<QWidget>(over), done](bool yes) { if (o) done(yes); }; };
    Window w;
    Chats &c = *w.chats;
    w.show();
    until([&] { return w.s->now["peers"].toArray().size() > 2; }), QTest::qWait(300);
    auto know = [&](const QString &who, const QJsonObject &news) { // the service says this of that friend from now on
        QJsonArray l = w.s->now["peers"].toArray();
        for (qsizetype n = 0; n < l.size(); n++) if (QJsonObject o = l[n].toObject(); o["id"] == who) { for (auto i = news.begin(); i != news.end(); ++i) o[i.key()] = i.value(); l[n] = o; }
        w.s->now["peers"] = l, w.s->now["ip"] = "127.0.0.1", emit w.s->changed(); // and a door can open there
    };
    auto key = [](int n) { return QString("%1").arg(n, 16, 16, QChar('0')); };
    auto tell = [&](int n, const char *state, const QJsonObject &more = {}) { // and this of a request
        QJsonObject o{{"peer", id}, {"key", key(n)}, {"mine", false}, {"at", 1.7982e12 + n}, {"state", state}, {"remote", "0"}};
        for (auto i = more.begin(); i != more.end(); ++i) o[i.key()] = i.value();
        emit w.s->chat(o);
    };
    auto went = [&](const QString &like) { const QRegularExpression r("^" + like + "$"); return until([&] { return !sent.filter(r).isEmpty(); }, 2000); };
    auto shot = [&](QWidget *x, const char *n) { if (x && qEnvironmentVariableIsSet("ELO_SCREEN_SHOT")) QTest::qWait(60), x->grab().save(qEnvironmentVariable("ELO_SCREEN_SHOT") + "/rights-" + n + ".png"); };
    auto shown = [](QWidget *x, const QString &t) { for (auto *l : x ? x->findChildren<QLabel *>() : QList<QLabel *>()) if (l->isVisible() && l->text().contains(t)) return true; return false; };
    auto menu = [&] { QMenu *m = nullptr; until([&] { m = qobject_cast<QMenu *>(QApplication::activePopupWidget()); return m && m->isVisible(); }, 1000); return m; };
    auto names = [](QMenu *m) { QStringList l; for (QAction *a : m ? m->actions() : QList<QAction *>()) l << a->text(); return l.join(", "); };
    auto pick = [](QMenu *m, int n) { if (m) m->actions().at(n)->trigger(), m->close(); };
    const QString one = "control " + id + " [0-9a-f]{16}";

    // I ask
    c.show(id);
    ChatWindow *k = c.windows[id];
    know(id, {{"admin", false}}), k->far_->click();
    OK("a PC with nothing to choose is asked at once", went(one) && !QApplication::activePopupWidget());
    sent.clear(), know(id, {{"admin", true}}), k->far_->click();
    QMenu *m = menu();
    OK("one that has Windows: with or without the administrator", names(m) == "Ask for remote access, Ask for access as administrator" && sent.filter("control").isEmpty(), names(m));
    shot(m, "menu"), pick(m, 0);
    OK("without", went(one));
    sent.clear(), k->far_->click(), pick(menu(), 1);
    OK("with", went(one + " 1"));
    know(id, {{"lets", true}}), k->far_->click(), m = menu();
    OK("and where I may come in at any time", names(m) == "Use this PC, Ask for access as administrator", names(m));
    m ? void(m->close()) : void(), know(id, {{"lets", false}});

    // a friend asks for this PC
    auto dialog = [&]() -> ControlDialog * { ControlDialog *d = nullptr; until([&] { for (auto *x : k->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ControlDialog *>(x); y && y->isVisible()) d = y; return !!d; }, 3000); return d; };
    auto accept = [&](int n) { auto *b = dynamic_cast<FileBubble *>(k->shown.value(key(n))); if (b) b->yes->click(); return b ? dialog() : nullptr; };
    const QRect desk_ = w.screen()->availableGeometry();
    auto inside = [&](QWidget *x) { return x->frameGeometry().top() >= desk_.top() && x->frameGeometry().bottom() <= desk_.bottom(); };
    k->move(900, desk_.bottom() - 400); // the question grows over its lower end
    tell(100, "wait", {{"wish", true}});
    OK("the request says as what", until([&] { return shown(k->shown.value(key(100)), "wants to use your PC as administrator"); }, 2000));
    shot(k, "asked");
    QPointer<ControlDialog> d = accept(100);
    if (!d) return ok("the question", false), 1;
    OK("so does the question, and it is marked already", d->admin->isVisible() && d->admin->isChecked() && shown(d, "Bob asks for it. Answers when Windows") && !d->refused->isVisible());
    OK("with its buttons on the screen", until([&] { return inside(d); }, 1000), QString("%1 to %2 of %3").arg(d->frameGeometry().top()).arg(d->frameGeometry().bottom()).arg(desk_.bottom()));
    shot(d, "accept"), d->yes->click();
    OK("Let in: first Windows asks, about this friend and this time", asked == id + " " + key(100) && d->isVisible() && !d->yes->isEnabled() && !d->admin->isEnabled() && d->yes->text() == "Answer Windows…" && !c.serving, asked);
    shot(d, "answer"), windows(false);
    OK("no: nobody is in, and it is off", d && d->isVisible() && !d->admin->isChecked() && d->refused->isVisible() && d->yes->isEnabled() && d->yes->text() == "Let in" && !c.serving && inside(d), QString("%1 to %2 of %3").arg(d->frameGeometry().top()).arg(d->frameGeometry().bottom()).arg(desk_.bottom()));
    shot(d, "refused"), asked.clear(), sent.clear(), d->yes->click();
    OK("then without it, and nothing is asked", asked.isEmpty() && until([&] { return c.serving && c.serving->from && c.serving->sign; }) && went("take " + id + " " + key(100) + " \\d+ [0-9a-f]{32}") && until([&] { return !d; }));
    if (!c.serving || !c.serving->sign) return 1;
    tell(100, "going");

    // the sign, and who presses in it
    QPointer<Presence> p = static_cast<Presence *>(c.serving->sign.get());
    const QRect all = p->screen()->availableGeometry(), open = p->geometry();
    auto theirs = [&] { static const uint8_t b[] = {'b', 0, 1, 'b', 0, 0}; auto &q = *c.serving->job->puppet; q.use(c.serving->from->hands()), q.feed(b, sizeof b, [](char) {}); };
    OK("the sign says who, beside the middle", p->isVisible() && p->text->text() == "Bob is using this PC" && p->keys->isVisible() && p->fold->isVisible() && !p->dot->isVisible() && open.x() > all.center().x() + 100 && all.contains(open), QString("%1 %2 %3 x %4").arg(open.x()).arg(open.y()).arg(open.width()).arg(open.height()));
    shot(p, "sign"), p->fold->click();
    OK("hidden: only a dot at the edge is left", p->isVisible() && p->dot->isVisible() && !p->text->isVisible() && !p->halt->isVisible() && !p->fold->isVisible() && p->width() < 60 && p->height() < 24 && p->y() == all.y() && open.x() < p->x() && p->geometry().right() < open.right(), QString("%1 %2 %3 x %4").arg(p->x()).arg(p->y()).arg(p->width()).arg(p->height()));
    shot(p, "dot"), p->dot->click();
    OK("and it comes back where it was", p->geometry() == open && p->text->isVisible() && p->halt->isVisible() && p->fold->isVisible() && !p->dot->isVisible());
    theirs(), p->halt->click(), QTest::qWait(50);
    OK("the friend presses Stop there: is that meant?", c.serving && p && p->text->text() == "End the access?" && p->no->isVisible() && p->halt->isVisible() && !p->fold->isVisible() && !p->keys->isVisible());
    shot(p, "sure"), p->no->click(), QTest::qWait(50);
    OK("no: it goes on", c.serving && p && p->text->text() == "Bob is using this PC" && !p->no->isVisible() && p->fold->isVisible());
    theirs(), p->halt->click(), p->sure.start(30), QTest::qWait(120);
    OK("no answer: it goes on too", c.serving && p && p->text->text() == "Bob is using this PC" && !p->no->isVisible());
    p->admin(true);
    OK("it says when the friend is administrator", p->text->text() == "Bob is using this PC as administrator" && p->width() > open.width());
    shot(p, "sign-admin"), p->admin(false);

    // changed while it goes on
    auto change = [&]() -> ControlDialog * { auto *b = k->used->findChild<QPushButton *>("tune"); return b ? b->click(), dialog() : nullptr; };
    OK("Change has it", (d = change()) && d->admin->isVisible() && !d->admin->isChecked());
    if (!d) return 1;
    asked.clear(), d->admin->click();
    OK("turned on: Windows asks", asked == id + " " + key(100) && !d->yes->isEnabled());
    windows(false);
    OK("no: it stays off", !d->admin->isChecked() && d->refused->isVisible() && d->yes->isEnabled() && d->yes->text() == "Done");
    d->admin->click(), windows(true), tell(100, "going", {{"admin", true}});
    OK("yes: on, with nothing else to press", d && d->isVisible() && d->admin->isChecked() && !d->refused->isVisible() && c.serving);
    shot(d, "change"), sent.clear(), d->yes->click(), until([&] { return !d; });
    OK("and it is still marked the next time", (d = change()) && d->admin->isChecked());
    asked.clear(), d ? d->admin->click() : void();
    OK("turned off at once, with no question", asked.isEmpty() && went("admin off " + id + " " + key(100)) && d && !d->admin->isChecked());
    d ? d->yes->click() : void(), tell(100, "going"), until([&] { return !d; });

    // over
    theirs(), p->halt->click(), QTest::qWait(20), theirs(), p->halt->click();
    OK("the friend presses Stop twice: over", until([&] { return !c.serving && !p; }, 2000) && went("drop " + id + " " + key(100)));
    tell(100, "cancelled"), QTest::qWait(1200);
    tell(101, "wait", {{"wish", true}}), d = accept(101);
    if (!d) return ok("the second question", false), 1;
    asked.clear(), sent.clear(), d->yes->click(), windows(true);
    OK("yes to Windows: in at once, as administrator", asked == id + " " + key(101) && until([&] { return c.serving && c.serving->sign && !d; }));
    if (!c.serving || !(p = static_cast<Presence *>(c.serving->sign.get()))) return 1;
    tell(101, "going", {{"admin", true}}), p->halt->click();
    OK("whoever sits here presses Stop: over at once", until([&] { return !c.serving && !p; }, 2000));
    tell(101, "cancelled"), QTest::qWait(1200);
    tell(102, "wait", {{"wish", true}}), d = accept(102);
    if (!d) return ok("the third question", false), 1;
    d->yes->click(), tell(102, "wait", {{"wish", true}, {"admin", true}}), d->no->click(), until([&] { return !d; }), windows(true), d = accept(102);
    sent.clear(), d ? d->admin->click(), d->yes->click() : void();
    OK("another mind after that yes counts", went("admin off " + id + " " + key(102)) && until([&] { return c.serving && c.serving->sign; }));
    c.unserve(), tell(102, "cancelled");
    tell(103, "wait", {{"wish", true}}), d = accept(103), d ? d->yes->click() : void(), tell(103, "cancelled");
    OK("the friend gives up while Windows asks: the question goes away", until([&] { return !d; }, 2000) && (windows(true), QTest::qWait(100), !c.serving));
    tell(104, "wait"), d = accept(104);
    OK("a request without it: off, and whoever wants marks it", d && d->admin->isVisible() && !d->admin->isChecked() && !shown(d, "asks for it"));
    d ? d->no->click() : void(), remote::has_admin = false, until([&] { return !d; }), d = accept(104);
    OK("where there is no Windows it is not there", d && !d->admin->isVisible() && !d->admin->isChecked());
    d ? d->no->click() : void(), remote::has_admin = true, tell(104, "cancelled");

    // for good, in the properties of the friend
    know(id, {{"trust", 3}});
    QPointer<FriendDialog> f;
    auto *page = new TrustPage(&c, id);
    f = new FriendDialog(w.s, &w, id, page), f->setAttribute(Qt::WA_DeleteOnClose), f->show(), f->tabs->setCurrentWidget(page), QTest::qWait(50);
    OK("the friend who needs no question: also as administrator", page->admin->isVisible() && !page->admin->isChecked() && f->height() < 620, QString("%1 tall").arg(f->height()));
    shot(f, "trust"), page->admin->click();
    OK("Windows asks, about this friend at any time", asked == id && !page->admin->isEnabled() && page->said->text() == "Answer Windows…", asked);
    windows(false);
    OK("no", page->admin->isEnabled() && !page->admin->isChecked() && page->said->text().startsWith("Windows did not get your yes"));
    page->admin->click(), windows(true), know(id, {{"trust_admin", true}});
    OK("yes", page->admin->isChecked() && !page->said->isVisible());
    sent.clear(), page->admin->click();
    OK("off again, with no question", went("admin off " + id));
    know(id, {{"trust", 0}, {"trust_admin", false}});
    OK("and none of it for a friend who has to ask", !page->admin->isVisible() && !page->may->isVisible());
    sent.clear(), page->go->click(), m = menu();
    OK("the button there has both ways too", names(m) == "Ask for remote access, Ask for access as administrator" && f && f->isVisible());
    pick(m, 1);
    OK("and then shows the chat", went(one + " 1") && until([&] { return !f; }, 2000));

    // the PC of the friend, seen from here
    auto here = std::make_shared<ScreenJob>();
    here->wire = std::make_unique<Wire>();
    QPointer<RemoteView> v = new RemoteView(w.s, key(200), id, here);
    k->seat(v);
    auto learns = [&](const QJsonObject &more) {
        QJsonObject o{{"can", 3}, {"screens", QJsonArray{QJsonArray{1280, 800}}}, {"screen", 0}, {"pads", true}};
        for (auto i = more.begin(); i != more.end(); ++i) o[i.key()] = i.value();
        { std::lock_guard<std::mutex> g(here->lock); here->facts = QJsonDocument(o).toJson(QJsonDocument::Compact); }
        v->learn();
        return v->tip->isVisible() ? v->tip->text() : QString();
    };
    const QString back = "Ctrl+Alt+Shift+Z gives your mouse and keyboard back", above = "That window belongs to the administrator: only somebody at that PC can use it", asks = "Windows is asking something on that PC. Only somebody there can answer", with = ", or you with administrator access";
    QString t = learns({{"bars", 0}, {"admin", true}});
    OK("in as administrator: it says so", t == "You are administrator on that PC. " + back, t);
    t = learns({{"bars", 0}, {"admin", false}});
    OK("not any more", t == "You are not administrator on that PC any more", t);
    t = learns({{"bars", 0}, {"admin", true}});
    OK("and again", t == "You are administrator on that PC now", t);
    t = learns({{"bars", 2}, {"admin", true}});
    OK("a question that even that does not reach", t == asks + ".", t);
    t = learns({{"bars", 0}, {"admin", true}});
    OK("over", t.isEmpty(), t);
    learns({{"bars", 0}, {"admin", false}}), t = learns({{"bars", 1}, {"admin", false}});
    OK("a window of the administrator, and what helps", t == above + with, t);
    t = learns({{"bars", 2}, {"admin", false}});
    OK("the question of Windows, and what helps", t == asks + with + ".", t);
    t = learns({{"bars", 2}, {"admin", false}, {"wait", true}}), t = learns({{"bars", 2}, {"admin", false}, {"wait", false}});
    OK("that stays there for as long as it takes", t == asks + with + ".", t);
    shot(k, "asks"), t = learns({{"bars", 3}, {"admin", true}});
    OK("a PC that is locked", t == "That PC is locked. Only somebody there can unlock it.", t);
    t = learns({{"bars", 0}, {"admin", true}});
    OK("and open again", t.isEmpty(), t);
    learns({{"barred", false}}), t = learns({{"barred", true}});
    OK("a version before this one says less", t == above, t);
    if (v) v->close();

    // all of it fits in the other language too
    pt = true;
    ControlDialog in(&w, "Um amigo com um nome bem comprido", 3, true, true, false, true);
    Presence sign("Um amigo com um nome bem comprido", [] {}, true);
    in.show(), QTest::qWait(50), shot(&in, "accept-pt"), shot(&sign, "sign-pt");
    OK("in Portuguese as well", in.width() < 460 && in.height() < 760 && sign.width() < 760 && all.contains(sign.geometry()), QString("%1 x %2, sign %3 x %4").arg(in.width()).arg(in.height()).arg(sign.width()).arg(sign.height()));
    service.kill(), service.waitForFinished(1000);
    return bad;
}
#else
// t_view T_HANDS FOLDER: on a real desktop, that holds the mouse and the keyboard
// as it does for anybody. The other PC is made up, and in this same process.
static int real_view(QApplication &app, const char *t_hands, const QString &folder)
{
    diary = folder + "/diary", QFile::remove(diary);
    made_far = [] { return new Desk; };
    QProcess hands;
    std::function<void(const QString &)> order = [&](const QString &o) { hands.write(o.toUtf8() + '\n'), hands.waitForBytesWritten(200); };
#ifndef Q_OS_WIN
    if (app.platformName() == "xcb") { // no portal is needed to move things there
        void *x = dlopen("libX11.so.6", RTLD_NOW | RTLD_GLOBAL), *t = dlopen("libXtst.so.6", RTLD_NOW);
        if (!x || !t) return ok("the hands", false), 1;
        auto open = reinterpret_cast<void *(*)(const char *)>(dlsym(x, "XOpenDisplay"));
        auto flush = reinterpret_cast<int (*)(void *)>(dlsym(x, "XFlush"));
        auto key = reinterpret_cast<int (*)(void *, unsigned, int, unsigned long)>(dlsym(t, "XTestFakeKeyEvent")), button = reinterpret_cast<int (*)(void *, unsigned, int, unsigned long)>(dlsym(t, "XTestFakeButtonEvent"));
        auto to = reinterpret_cast<int (*)(void *, int, int, int, unsigned long)>(dlsym(t, "XTestFakeMotionEvent"));
        auto by = reinterpret_cast<int (*)(void *, int, int, unsigned long)>(dlsym(t, "XTestFakeRelativeMotionEvent"));
        order = [=, d = open(nullptr), size = app.primaryScreen()->size()](const QString &o) {
            const QStringList l = o.split(' ');
            const double a = l[1].toDouble(), b = l[2].toDouble();
            static const unsigned five[] = {1, 3, 2, 8, 9};
            if (l[0] == "key") key(d, unsigned(a) + 8, int(b), 0);
            else if (l[0] == "at") to(d, -1, int(std::lround(a * (size.width() - 1))), int(std::lround(b * (size.height() - 1))), 0);
            else if (l[0] == "by") by(d, int(a), int(b), 0);
            else if (l[0] == "button") button(d, five[int(a)], int(b), 0);
            else if (l[0] == "wheel") button(d, b > 0 ? 5 : 4, 1, 0), button(d, b > 0 ? 5 : 4, 0, 0);
            flush(d);
        };
    } else
#endif
    {
        hands.start(t_hands, {"obey", "50"}), hands.setReadChannel(QProcess::StandardOutput);
        if (!until([&] { return hands.canReadLine(); }, 15000)) return ok("the hands", false), 1;
        if (QByteArray l = hands.readLine(); l.trimmed() != "ready") return ok("the hands", false, l), 1;
    }
    qputenv("ELO_SOCK", "/nonexistent"), app.setQuitOnLastWindowClosed(false);
    Window w;
    Chats &c = *w.chats;
    c.show("a1b2c3d4");
    ChatWindow *k = c.windows["a1b2c3d4"];
    QTest::qWait(400);
    auto there = std::make_shared<ScreenJob>(), here = std::make_shared<ScreenJob>();
    std::shared_ptr<Capture> from(Capture::make(true));
    bool ready_ = false;
    from->ready = [&](bool) { ready_ = true; }, from->start({}), until([&] { return ready_; });
    there->from = from, there->fps = 60, there->puppet = std::make_shared<control::Puppet>(), there->puppet->allow(control::All), there->token = here->token = QByteArray(16, 'x');
    auto tell = [&] {
        QJsonArray l;
        for (QSize z : from->screens()) l.append(QJsonArray{z.width(), z.height()});
        there->state(QJsonDocument(QJsonObject{{"can", 7}, {"screens", l}, {"screen", from->screen()}, {"pads", true}}).toJson(QJsonDocument::Compact));
    };
    tell(), there->puppet->screen = [&](int n) { QMetaObject::invokeMethod(&app, [&, n] { from->screen(n), tell(); }, Qt::QueuedConnection); };
    here->wire = std::make_unique<Wire>();
    sockaddr_in a{};
    socklen_t n = sizeof a;
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int door = new_socket(true);
    if (::bind(door, reinterpret_cast<sockaddr *>(&a), sizeof a) || ::listen(door, 1) || ::getsockname(door, reinterpret_cast<sockaddr *>(&a), &n)) return 1;
    std::thread one([&] { serve_screen(there, door, a.sin_addr.s_addr); }), two([&] { use_screen(here, a.sin_addr.s_addr, ntohs(a.sin_port)); });
    auto *v = new RemoteView(w.s, "k", "a1b2c3d4", here);
    k->seat(v), k->chat(false), v->setFocus();
    qint64 read_to = 0;
    QStringList notes;
    auto news = [&](const QString &like) {
        QFile f(diary);
        if (f.open(QIODevice::ReadOnly) && f.seek(read_to)) { QByteArray b = f.readAll(); b.truncate(b.lastIndexOf('\n') + 1), read_to += b.size(), notes += QString::fromUtf8(b).split('\n', Qt::SkipEmptyParts); }
        return notes.contains(like);
    };
    auto forget = [&] { news(""), notes.clear(); };
    auto tap = [&](int code) { order(QString("key %1 1").arg(code)), QTest::qWait(40), order(QString("key %1 0").arg(code)), QTest::qWait(40); };
    auto shot = [&](const char *f) { if (!qEnvironmentVariableIsEmpty("SHOT")) QTest::qWait(300), QProcess::execute("sh", {"-c", qEnvironmentVariable("SHOT") + " " + folder + "/" + f + ".png"}); };
    OK("the picture", until([&] { return v->can() == 7 && here->h > 0; }), QString("%1 x %2").arg(here->w.load()).arg(here->h.load()));
    OK("the window is in front, with the hands in the other PC", until([&] { return v->hasFocus() && k->isActiveWindow(); }, 4000));
    if (qEnvironmentVariableIsSet("ANSWER")) { // the desktop has a question about the keys
        QProcess a;
        QTest::qWait(1200), a.start("sh", {"-c", qEnvironmentVariable("ANSWER")}), until([&] { return a.state() == QProcess::NotRunning; }, 5000), QTest::qWait(1500); // it goes away slowly
        OK("the question of the desktop answered, and back in the picture", until([&] { return v->hasFocus() && k->isActiveWindow(); }, 3000));
    }
    tap(42), QTest::qWait(400); // GNOME without a keyboard gets one with the first key, and nobody hears that one
    shot("view"), order("key 29 1"), order("key 56 1"), order("key 42 1"), order("key 33 1"), order("key 33 0"), order("key 42 0"), order("key 56 0"), order("key 29 0");
    OK("three keys and F: the whole screen", until([&] { return k->isFullScreen() && v->size() == k->screen()->size(); }, 5000), QString("%1 x %2, scale %3").arg(v->width()).arg(v->height()).arg(v->devicePixelRatioF()));
    QTest::qWait(700), forget();
    const QRectF r = v->area(); // black bars where the shape is another one
    auto spot = [&](double x, double y) { return QString("at %1 %2").arg((r.x() + x * (r.width() - 1)) / v->width()).arg((r.y() + y * (r.height() - 1)) / v->height()); };
    double worst = 0;
    QStringList told;
    for (auto p : {QPointF(.5, .5), QPointF(.1, .2), QPointF(.9, .8)}) {
        notes.clear(), order(spot(p.x(), p.y())), QTest::qWait(150), news("");
        QStringList l = notes.filter("at ");
        worst = l.isEmpty() ? 9 : qMax(worst, std::hypot(l.last().split(' ')[1].toDouble() - p.x(), l.last().split(' ')[2].toDouble() - p.y())), told << (l.isEmpty() ? "none" : l.last());
    }
    OK("the mouse is there where it is here", worst < .003, QString("%1, %2, picture %3 %4 %5x%6").arg(worst).arg(told.join(", ")).arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()));
    order(spot(.5, .5)), QTest::qWait(100), order("button 0 1"), order("button 0 0"), order("wheel 0 120");
    OK("click and wheel", until([&] { return news("button 0 0") && !notes.filter("wheel 0 ").isEmpty(); }, 3000), notes.filter("wheel").join(", "));
    forget(), tap(30), order("key 56 1"), QTest::qWait(40), tap(15), order("key 56 0"), QTest::qWait(150), tap(125), tap(1);
    const QStringList tab = qEnvironmentVariableIsSet("KEEPS_TAB") ? QStringList() : QStringList({"key 15 1", "key 15 0"}); // this desktop does not let go of it
    OK("Alt and Tab, the key of the system and Escape go there, and nothing happens here", until([&] { return news("key 1 0"); }, 3000) && notes.filter("key") == QStringList({"key 30 1", "key 30 0", "key 56 1"}) + tab + QStringList({"key 56 0", "key 125 1", "key 125 0", "key 1 1", "key 1 0"}) && v->hasFocus() && k->isActiveWindow(), notes.filter("key").join(", "));
    shot("keys");
    // a game there
    desk->pointer([](Capture::Pointer &p) { p.seen = false; }), QTest::qWait(150);
    for (int i = 0; i < 40 && !v->playing(); i++) order(QString("by %1 0").arg(i % 2 ? 3 : -3)), QTest::qWait(20);
    OK("a game that hides the pointer: the mouse is held here", v->playing(), v->playing() ? "" : "no");
    QTest::qWait(200), forget();
    for (int i = 0; i < 50; i++) order("by 40 -8"), QTest::qWait(6); // far more than the screen has
    QTest::qWait(200), news("");
    int x = 0, y = 0;
    for (const QString &l : notes.filter("by ")) x += l.split(' ')[1].toInt(), y += l.split(' ')[2].toInt();
    const bool put_back = app.platformName() == "xcb"; // there it is put back in the middle each time, and what comes in that moment is lost
    OK("it goes on without an edge, exactly as far", put_back ? x > 1850 && x <= 2000 && y == -x / 5 : x == 2000 && y == -400, QString("%1 %2 of 2000 -400").arg(x).arg(y));
    desk->pointer([](Capture::Pointer &p) { p.seen = true; });
    OK("and free again when the pointer is back", until([&] { return !v->playing(); }, 3000));
    forget(), order(spot(.25, .75)), QTest::qWait(200), news("");
    OK("where it is counts again", !notes.filter("at 0.250 0.7").isEmpty() || !notes.filter("at 0.249").isEmpty() || !notes.filter("at 0.251").isEmpty(), notes.join(", "));
    // the bar and its menu, and the hands go on there afterwards
    auto press = [&](QWidget *b, int left = 0) { // in the middle, or so far from its right edge
        const QPointF at = QPointF(b->mapToGlobal(QPoint(left ? b->width() - left : b->width() / 2, b->height() / 2))) - QPointF(v->mapToGlobal(QPoint()));
        order(QString("at %1 %2").arg(at.x() / (v->width() - 1)).arg(at.y() / (v->height() - 1))), QTest::qWait(200), order("button 0 1"), QTest::qWait(40), order("button 0 0");
    };
    auto menu = [&] { return qobject_cast<QMenu *>(QApplication::activePopupWidget()); };
    order(spot(.5, .3)), QTest::qWait(200), press(v->tab, 17);
    OK("the handle opens the bar", until([&] { return v->bar->isVisible(); }, 3000));
    press(v->tune);
    OK("and that one the options", until([&] { return menu() && menu()->isVisible(); }, 3000));
    shot("menu"), forget(), tap(30), tap(1);
    OK("Escape closes them, and none of it goes there", until([&] { return !menu(); }, 3000) && !news("key 30 1") && notes.filter("key").isEmpty(), notes.filter("key").join(", "));
    until([&] { return v->hasFocus() && k->isActiveWindow(); }, 3000), QTest::qWait(500), forget(), tap(30);
    OK("then the keys go there again", until([&] { return news("key 30 0"); }, 3000) && v->hasFocus() && k->isActiveWindow(), QString("%1 %2").arg(v->hasFocus()).arg(k->isActiveWindow()));
    // the screens of that PC
    auto lit = [&](int n) { return until([&] { std::lock_guard<std::mutex> g(here->lock); return !here->image.isNull() && (here->image.height() > here->image.width()) == (n == 1); }, 4000) && until([&] { return v->tab->each.value(n) && v->tab->each[n]->isChecked(); }, 1000); };
    order(spot(.5, .3)), QTest::qWait(200), press(v->tab->each.value(1));
    OK("a click on the number 2 brings that screen, and the hands stay there", lit(1) && v->hasFocus() && k->isActiveWindow());
    shot("second"), forget(), order("key 29 1"), order("key 56 1"), order("key 42 1"), tap(105);
    OK("three keys and an arrow go back to the first", lit(0) && v->hasFocus() && k->isActiveWindow());
    tap(3), lit(1), tap(105), order("key 42 0"), order("key 56 0"), order("key 29 0");
    auto sorted = [](QStringList l) { l.sort(); return l; }; // X11 may say that they are up before their events come
    OK("that PC only hears of the three", lit(0) && until([&] { return news("key 29 0") && news("key 56 0") && news("key 42 0"); }, 3000) && sorted(notes.filter("key")) == sorted({"key 29 1", "key 56 1", "key 42 1", "key 42 0", "key 56 0", "key 29 0"}), notes.filter("key").join(", "));
    // out of it
    order("key 29 1"), order("key 56 1"), order("key 42 1"), order("key 44 1"), order("key 44 0"), order("key 42 0"), order("key 56 0"), order("key 29 0"), QTest::qWait(300);
    OK("three keys and Z: the hands are here again", !v->hasFocus());
    forget();
    tap(30), QTest::qWait(150), news("");
    OK("and nothing goes there", notes.isEmpty(), notes.join(", "));
    order("at .5 .7"), QTest::qWait(150), order("button 0 1"), order("button 0 0");
    OK("a click goes back in", until([&] { return v->hasFocus() && news("button 0 0"); }, 3000));
    here->stop = there->stop = true, one.join(), two.join(), hands.kill(), hands.waitForFinished(500);
    return bad;
}
#endif

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
#ifdef REAL_GRIP
    QStandardPaths::setTestModeEnabled(true), look::dress(app), QGuiApplication::setDesktopFileName("elo");
#ifdef Q_OS_WIN
    WSADATA sockets;
    (void)WSAStartup(MAKEWORD(2, 2), &sockets);
#endif
    if (argc > 3) { // t_view FOLDER dialog go: what "Accept" brings, and what makes controllers possible here
        diary = argv[1];
        ControlDialog d(nullptr, "Ana", control::All, true, true, false);
        QString was;
        d.show(), QTest::qWait(700), d.grab().save(diary + "/accept.png"), printf("INFO %d x %d, possible %d\n", d.width(), d.height(), control::PadsOut::possible());
        if (!strcmp(argv[3], "go")) {
            d.help->get->click();
            OK("a controller is possible here now", until([&] { if (QString n = d.help->why->text(); n != was) was = n, printf("INFO %s\n", n.toUtf8().constData()), fflush(stdout), d.grab().save(diary + "/accept-busy.png"); return d.help->isHidden(); }, 60000), d.help->why->text());
        }
        return QTest::qWait(500), d.grab().save(diary + "/accept-done.png"), printf("INFO %d x %d\n", d.width(), d.height()), bad;
    }
    if (argc > 2) return real_view(app, argv[1], argv[2]);
#else
    if (argc == 2 && !strcmp(argv[1], "rights")) return rights(app);
    const bool ana = !strcmp(argv[2], "ana");
    QStandardPaths::setTestModeEnabled(true), qputenv("ELO_SOCK", argv[1]);
    diary = QDir(argv[3]).absoluteFilePath("../diary");
    made_far = [] { return new Desk; };
    look::dress(app);
    Window w;
    app.setQuitOnLastWindowClosed(false);
    Chats &c = *w.chats;
    auto peer = [&] { return w.s->now["peers"].toArray().at(0).toObject(); };
    if (!strcmp(argv[2], "hidden")) { // as the icon starts it when nobody is at this PC
        bool in = false, alone = true, sign = false, told = false;
        QTimer look;
        QElapsedTimer left;
        QObject::connect(&look, &QTimer::timeout, &app, [&] {
            for (QWidget *x : QApplication::topLevelWidgets()) if (x->isVisible() && (!c.serving || x != c.serving->sign.get())) alone = false;
            if (!told && !peer()["id"].toString().isEmpty()) told = true, wrote("ready");
            if (c.serving) in = in || c.serving->can == 3, sign = sign || (c.serving->sign && c.serving->sign->isVisible()), left.start();
        });
        c.only_serve(), look.start(20), QTimer::singleShot(45000, &app, [&] { app.exit(9); });
        int r = app.exec();
        OK("the friend is let in", in);
        OK("no window opens, only the sign", alone && sign, QString("%1 %2").arg(alone).arg(sign));
        OK("and all of it goes away after the friend", !r && !alive && left.elapsed() < 17000, QString("%1 ms").arg(left.elapsed()));
        return bad;
    }
    w.show();
    if (!until([&] { return peer()["remote"].toBool(); }, 20000)) return ok("the friend knows what this is", false), 1;
    const QString id = peer()["id"].toString();
    c.show(id);
    QPointer<ChatWindow> k = c.windows[id];
    auto item = [&] { ItemP r; for (const ItemP &i : c.all[id]) if (!i->remote.isEmpty()) r = i; return r; };
    auto is = [&](const char *st) { ItemP i = item(); return i && i->state == st; };
    auto count = [&] { int n = 0; for (const ItemP &i : c.all[id]) n += !i->remote.isEmpty(); return n; };
    auto say = [&](const QString &t) { w.s->send("say " + id + " " + t); };
    auto said = [&](const QString &t, int ms = 15000) { return until([&] { for (const ItemP &i : c.all[id]) if (!i->mine && i->text == t) return true; return false; }, ms); };
    auto shot = [&](QWidget *x, const char *n) { if (qEnvironmentVariableIsSet("ELO_SCREEN_SHOT")) x->grab().save(qEnvironmentVariable("ELO_SCREEN_SHOT") + "/" + n + ".png"); };
    auto bubble = [&](bool yes) { auto *b = dynamic_cast<FileBubble *>(k->shown.value(item()->key)); auto *q = b ? yes ? b->yes : b->no : nullptr; bool there = q && !q->isHidden(); if (there) q->click(); return there; };
    auto dialog = [&](QWidget *of) { ControlDialog *d = nullptr; until([&] { for (auto *x : of->findChildren<QDialog *>()) if (auto *y = dynamic_cast<ControlDialog *>(x); y && y->isVisible()) d = y; return !!d; }, 3000); return d; };
    if (ana) {
        remote::file().clear();
        OK("the request comes in", until([&] { return is("wait"); }, 20000) && !item()->mine && item()->remote == "0");
        shot(k, "asked"), QTest::qWait(300);
        OK("nothing happens before the yes", !c.serving && !alive && !desk);
        marked = true;
        OK("it has a button to accept", bubble(true));
        ControlDialog *d = dialog(k);
        auto *once = d ? d->findChildren<QPushButton *>().value(0) : nullptr;
        for (auto *b : d ? d->findChildren<QPushButton *>() : QList<QPushButton *>()) if (b->text() == "Choose again") once = b;
        auto shown = [&](const char *t) { for (auto *l : d ? d->findChildren<QLabel *>() : QList<QLabel *>()) if (l->isVisible() && l->text().startsWith(t)) return true; return false; };
        const bool before = once && once->isVisible() && shown("Your friend sees the screens that you marked") && !shown("The desktop asks too");
        if (d) shot(d, "marked");
        if (once) once->click();
        OK("a desktop that remembers which screens: they can be chosen again", before && !once->isVisible() && !marked && shown("The desktop asks too"));
        question.clear();
        OK("the yes brings the three choices", d && d->may->isVisible() && d->may->each[2]->text() == "Controller" && !d->help->isVisible());
        if (!d) return 1;
        OK("mouse and keyboard at first", d->may->bits() == (control::Mouse | control::Keys));
        OK("whoever sits here comes first, and there is a key to end it", d->first->isVisible() && d->first->isChecked() && shown("You come first") && shown("When you use this PC, ") && shown("%1 will see") == false && [&] { for (auto *l : d->findChildren<QLabel *>()) if (l->isVisible() && l->text().contains("Ctrl+F3 throws")) return true; return false; }());
        shot(d, "choose"), d->may->each[2]->click();
        OK("all three can be marked", d->may->bits() == control::All);
        int up = 0; // the icon or a notice calls the chat: its question comes to the front with it
        QObject::connect(d->windowHandle(), &QWindow::visibleChanged, d, [&](bool on) { up += on; });
        d->activateWindow(), QTest::qWait(50), c.show(id), QTest::qWait(100);
        OK("the question stays when the chat is called again", up == 1 && d->isVisible() && QApplication::activeModalWidget() == d && d->may->bits() == control::All, QString("shown %1 times").arg(up));
        FakeOwner::blind = true, d->yes->click();
        OK("it begins", until([&] { return is("going") && c.serving && c.serving->from; }) && desk && desk->asked.away && c.serving->can == control::All);
        OK("the chat says who uses this PC, with a way to end it", until([&] { return k->used->isVisible() && k->used_text->text().contains("Using this PC"); }), k->used_text->text());
        OK("and so do the main window and the sign over everything", w.findChild<QPushButton *>("sharing")->isVisible() && c.serving->sign && c.serving->sign->isVisible());
        OK("this one hears the PC without the talk apps", Tone::asked == Hearing::NoTalk, Tone::asked);
        until([&] { return item()->began.isValid() && item()->began.elapsed() > 1200; }), shot(k, "used"), c.serving ? shot(c.serving->sign.get(), "sign") : void();
        said("a mover", 40000); // Bob wants to see somebody else move the mouse
        if (desk) desk->pointer([](Capture::Pointer &p) { p.x = .25, p.y = .75; });
        said("esconde", 30000);
        if (desk) desk->pointer([](Capture::Pointer &p) { p.seen = false; });
        said("mostra", 30000);
        if (desk) desk->pointer([](Capture::Pointer &p) { p.seen = true; });
        // Ana does something at her own PC
        said("mexe", 30000), FakeOwner::does(false);
        OK("whoever sits here is first", c.serving && c.serving->job->puppet->waits() > 2500 && until([&] { return c.serving->waits; }, 1000));
        said("e agora", 30000);
        control::PadState hand;
        hand.on = true, FakePadsIn::now ? FakePadsIn::now->news(0, hand) : void(), QTest::qWait(100);
        const bool table = c.serving && !c.serving->waits;
        hand.lx = 30000, FakePadsIn::now ? FakePadsIn::now->news(0, hand) : void();
        OK("a controller here counts when somebody plays with it", table && until([&] { return c.serving && c.serving->waits; }, 1000));
        QTest::qWait(3500);
        const bool all_the_time = c.serving && c.serving->waits;
        hand.lx = 0, FakePadsIn::now ? FakePadsIn::now->news(0, hand) : void();
        OK("as long as that is", all_the_time && until([&] { return c.serving && !c.serving->waits; }, 5000));
        k->used->findChild<QPushButton *>("tune")->click(), d = dialog(k);
        if (d) d->first->click(), d->yes->click();
        FakeOwner::does(false), QTest::qWait(150);
        OK("turned off: both at once", d && c.serving && !c.serving->first && !c.serving->waits && !c.serving->job->puppet->waits() && !remote::first() && !FakePadsIn::now && is("going"));
        k->used->findChild<QPushButton *>("tune")->click(), d = dialog(k);
        if (d) d->first->click(), d->yes->click();
        OK("and on again", c.serving && c.serving->first && remote::first() && FakePadsIn::now);
        OK("a PC that does not let the mouse and the keyboard be noticed: it says so", until([&] { return k->toast->text().startsWith("Elo cannot notice"); }, 9000), k->toast->text());
        FakeOwner::blind = false;
        say("segue");
        // fewer things, at once
        said("menos", 30000);
        k->used->findChild<QPushButton *>("tune")->click(), d = dialog(k);
        OK("Change shows what is marked", d && d->may->bits() == control::All && d->yes->text() == "Done");
        if (d) shot(d, "change"), d->may->each[1]->click(), d->may->each[2]->click(), d->yes->click();
        OK("only the mouse from now on", c.serving && c.serving->can == control::Mouse && c.serving->job->puppet->may() == control::Mouse && remote::usual() == control::Mouse && is("going"));
        // two of the three screens of this PC go away
        said("telas", 30000);
        Desk *was = desk;
        has = {{1600, 900}}, asks_again = true;
        if (was) was->stale();
        OK("the desktop asks again, and the friend knows why nothing moves", said("pergunta", 15000) && yes && c.serving && c.serving->next && is("going"));
        if (yes) yes();
        OK("another capture takes its place", until([&] { return desk && desk != was && c.serving && c.serving->from.get() == desk && alive == 1; }) && desk->asked.again && is("going"));
        say("trocou"), said("para", 30000);
        k->used->findChild<QPushButton *>("halt")->click();
        OK("stopped here: at once, and nothing is left", !c.serving && !k->used->isVisible() && until([&] { return !alive && is("cancelled"); }), item()->state);
        // a no
        until([&] { return is("wait"); }, 20000);
        const ItemP no = item(); // this one: the friend asks again at once, and then the last one is another
        OK("asked again, and refused", no && no->state == "wait" && bubble(false) && until([&] { return no->state == "refused"; }));
        // the desktop says no
        until([&] { return is("wait"); }, 20000), refuses = true, bubble(true), d = dialog(k);
        if (d) d->yes->click();
        OK("the desktop says no: told, and the friend does not wait", until([&] { return !c.serving && !item()->open(); }) && k->toast->text() == "The desktop said no", k->toast->text());
        refuses = false;
        // without asking
        w.s->send("trust " + id + " 3");
        const int had = count();
        OK("the friend may come in from now on", until([&] { return peer()["trust"].toInt() == 3; }));
        OK("and does, without a question", until([&] { return count() > had && is("going") && c.serving && c.serving->can == 3; }, 20000) && item()->remote == "3" && !dynamic_cast<FileBubble *>(k->shown.value(item()->key))->yes->isVisible());
        OK("the friend leaves", until([&] { return !c.serving && !item()->open(); }, 20000) && until([&] { return !alive; }), item()->state);
        say("volte");
        OK("and comes in again", until([&] { return c.serving && c.serving->from && is("going"); }, 20000) && said("aqui"));
        FakeOwner::does(true);
        const bool deaf = c.serving && c.serving->job->stop && !c.serving->job->puppet->may(); // before the window did anything
        OK("Ctrl and F3: out at once", deaf && until([&] { return !c.serving && !alive && !item()->open(); }, 2000), item()->state);
        OK("and that friend has to ask the next time", until([&] { return !peer()["trust"].toInt(); }));
        say("fora"), said("vi", 20000), w.s->send("trust " + id + " 3"), until([&] { return peer()["trust"].toInt() == 3; });
        // a desktop that only shows its screen
        only_shows = true, say("so ver");
        OK("both hear that it is only to watch", until([&] { return c.serving && c.serving->item->state == "going"; }, 20000) && k->toast->text().startsWith("This desktop does not let"), k->toast->text());
        OK("the friend leaves that too", until([&] { return !c.serving && !item()->open(); }, 20000));
        only_shows = false;
        // and the tab that turns that off
        auto *page = new TrustPage(&c, id);
        FriendDialog f(w.s, &w, id, page);
        f.show(), f.tabs->setCurrentWidget(page);
        OK("Properties shows it", page->always->isChecked() && page->may->isVisible() && page->may->bits() == 3 && f.height() < 520, QString("%1 tall").arg(f.height()));
        shot(&f, "trust"), page->may->each[2]->click();
        OK("one more of them", until([&] { return peer()["trust"].toInt() == 7; }));
        page->always->click();
        OK("off again", until([&] { return !peer()["trust"].toInt() && !page->always->isChecked() && !page->may->isVisible(); }));
        page->always->click();
        SureDialog *q = nullptr;
        until([&] { for (auto *x : f.findChildren<QDialog *>()) if (auto *y = dynamic_cast<SureDialog *>(x)) q = y; return !!q; }, 3000);
        OK("turning it on asks first", q && !peer()["trust"].toInt());
        if (q) shot(q, "sure"), q->reject();
        say("fim"), QTest::qWait(300);
        return bad;
    }
    if (qEnvironmentVariable("DRIVES") == "5") { // a real Windows, where a person answers. I have to ask, and see their screen
        auto view = [&]() -> RemoteView * { return k ? k->stage->first<RemoteView>() : nullptr; };
        auto as = [&](bool admin) { return view() && view()->j->h > 0 && !view()->facts.isEmpty() && view()->facts["admin"].toBool() == admin; };
        auto ask = [](const char *what) { printf("INFO %s\n", what), fflush(stdout); };
        auto press = [&](const char *what, const char *picture) { // winlab.py says where that is
            const QString at = QString(argv[3]) + "/press";
            ask(what);
            if (!until([&] { return QFile::exists(at); }, 40000) || !view()) return ok(what, false);
            QFile f(at);
            const QList<QByteArray> l = f.open(QIODevice::ReadOnly) ? f.readAll().simplified().split(' ') : QList<QByteArray>();
            f.remove();
            Wire &w = *view()->j->wire;
            w.say16('m', int(l.value(0).toDouble() * 65535), int(l.value(1).toDouble() * 65535)), QTest::qWait(250), w.say('b', 0, 1), QTest::qWait(60), w.say('b', 0, 0), QTest::qWait(1200), shot(k, picture);
        };
        OK("that Windows can let me in as administrator", until([&] { return peer()["admin"].toBool(); }, 20000) && !peer()["lets"].toBool());
        c.ask_control(id, true), ask("asked as administrator");
        OK("in, and administrator from the start", until([&] { return as(true); }, 120000), item() ? item()->state : QString());
        if (!view()) return 1;
        QTest::qWait(1200), shot(k, "windows-admin"), press("I press Stop there without meaning it", "windows-sure");
        OK("I am still in", view() && item()->open());
        press("then No", "windows-no"), press("I hide the sign", "windows-hidden"), press("and bring it back", "windows-back");
        OK("and none of that threw me out", view() && item()->open() && as(true));
        ask("they take it away");
        OK("not administrator any more", until([&] { return as(false); }, 60000) && view()->tip->text() == "You are not administrator on that PC any more", view() ? view()->tip->text() : QString());
        ask("they give it back, and say no to Windows at first");
        OK("administrator again", until([&] { return as(true); }, 90000) && view()->tip->text() == "You are administrator on that PC now", view() ? view()->tip->text() : QString());
        ask("they press Stop");
        OK("over at once", until([&] { return !view() && !item()->open(); }, 40000), item()->state);
        c.ask_control(id, false), ask("asked without it");
        OK("in, and not administrator", until([&] { return as(false); }, 60000));
        if (view()) view()->command('Q');
        OK("out", until([&] { return !view() && !item()->open(); }, 5000));
        return bad;
    }
    if (!strcmp(argv[2], "guest")) { // may come in at any time
        OK("I may use the PC of the friend", until([&] { return peer()["lets"].toBool(); }, 20000));
        if (!qEnvironmentVariableIsSet("DRIVES")) until([&] { QFile f(diary); return f.open(QIODevice::ReadOnly) && f.readAll().contains("ready"); }, 20000); // that PC has just been turned on
        c.ask_control(id);
        auto view = [&]() -> RemoteView * { return k ? k->stage->first<RemoteView>() : nullptr; };
        OK("in, with nobody there", until([&] { return view() && view()->j->h > 0 && view()->can() == 3; }, 20000), QString("%1 requests, the last one %2").arg(count()).arg(item() ? item()->state : "none"));
        QTest::qWait(1500);
        if (view() && qEnvironmentVariableIsSet("DRIVES")) { // a real PC, where something writes down what comes
            Wire &w = *view()->j->wire;
            auto at = [&](double x, double y) { w.say16('m', int(x * 65535), int(y * 65535)), QTest::qWait(150); };
            const QString drives = qEnvironmentVariable("DRIVES");
            if (drives == "3" || drives == "4") { // and where Windows asks for the permission of the administrator; 4: I am one there
                const bool admin = drives == "4";
                auto look = [&] { std::lock_guard<std::mutex> g(view()->j->lock); return view()->j->image.convertToFormat(QImage::Format_RGB32); };
                auto alike = [](const QImage &a, const QImage &b) { // how much of the middle, where Windows asks, in percent. Around it there is only the desktop, darker
                    int same = 0, all = 0;
                    if (a.size() != b.size()) return 0;
                    for (int y = a.height() * 3 / 10; y < a.height() * 7 / 10; y += 5) for (int x = a.width() * 36 / 100; x < a.width() * 64 / 100; x += 5, all++) { const QRgb p = a.pixel(x, y), q = b.pixel(x, y); same += std::abs(qGray(p) - qGray(q)) < 10; }
                    return all ? same * 100 / all : 0;
                };
                auto stops = [&] { return view() ? view()->facts["bars"].toInt(-1) : -1; };
                auto may = [&] { return !stops() && (!view()->tip->isVisible() || view()->tip->text().startsWith("You are administrator")); }; // nothing says that I cannot
                auto waits = [&] { return view() && view()->facts["wait"].toBool(); };
                auto tap = [&](std::initializer_list<int> l) { for (int c : l) w.key(c, 1), QTest::qWait(40); for (auto c = l.end(); c != l.begin();) w.key(*--c, 0), QTest::qWait(40); };
                auto ask = [](const char *what) { printf("INFO %s\n", what), fflush(stdout); };
                OK("that PC says how I am there", until([&] { return view() && view()->facts["admin"].toBool() == admin; }, 15000) && !stops(), QString::fromUtf8(QJsonDocument(view()->facts).toJson(QJsonDocument::Compact)));
                QTest::qWait(1000);
                const QImage before = look();
                ask("Windows asks now");
                if (!admin) {
                    OK("I am told that Windows asks, and that I cannot answer", until([&] { return stops() == Capture::Asks; }, 25000) && view()->tip->isVisible() && view()->tip->text().startsWith("Windows is asking"), view() ? view()->tip->text() : QString());
                    shot(k, "windows-asks"), tap({56, 21}), ask("and somebody there says yes");
                    OK("and when it is over", until([&] { return !stops() && !view()->tip->isVisible(); }, 25000));
                    view()->command('Q');
                    OK("out", until([&] { return !view() && !item()->open(); }, 5000));
                    return bad;
                }
                QElapsedTimer t;
                int same = 100;
                OK("I see the question", until([&] { return view() && (same = alike(before, look())) < 40; }, 25000), QString("%1 % as before").arg(same));
                QTest::qWait(1200), shot(k, "windows-asks-me");
                OK("and nothing stops me", may(), view()->tip->text());
                at(.3, .3), at(.4, .45), QTest::qWait(300);
                OK("with the pointer", std::abs(view()->there().x - .4) < .01 && std::abs(view()->there().y - .45) < .01 && view()->there().seen, QString("%1 %2 seen %3").arg(view()->there().x).arg(view()->there().y).arg(view()->there().seen));
                tap({56, 21}), t.start(); // Alt and Y
                OK("after my yes the desktop is back", until([&] { return (same = alike(before, look())) > 85; }, 15000), QString("%1 % as before, after %2 ms").arg(same).arg(t.elapsed()));
                QTest::qWait(500), shot(k, "windows-after"), ask("Windows asks once more");
                OK("a second question", until([&] { return alike(before, look()) < 40; }, 25000));
                QTest::qWait(1200), ask("somebody there moves the mouse");
                OK("whoever sits there comes first there too", until(waits, 20000));
                t.start(), tap({56, 21}), QTest::qWait(600);
                OK("my yes does not count", alike(before, look()) < 40 && waits());
                OK("for three seconds", until([&] { return !waits(); }, 8000) && t.elapsed() > 2000 && t.elapsed() < 4500, QString("%1 ms").arg(t.elapsed()));
                tap({1}); // Escape: no
                OK("then I say no", until([&] { return alike(before, look()) > 85; }, 15000));
                ask("a window of the administrator comes up");
                OK("I see it", until([&] { return alike(before, look()) < 40; }, 25000));
                QTest::qWait(800), at(.5, .5), w.say('b', 0, 1), QTest::qWait(60), w.say('b', 0, 0), QTest::qWait(100), tap({30}), tap({46});
                OK("and nothing stops me there", may(), view()->tip->text());
                ask("somebody there moves the mouse over it");
                OK("who sits there comes first over it too", until(waits, 20000) && until([&] { return !waits(); }, 8000));
                ask("somebody there locks it");
                OK("a lock keeps me out", until([&] { return stops() == Capture::Locked; }, 25000) && view()->tip->isVisible() && view()->tip->text().startsWith("That PC is locked"), QString("%1 %2").arg(stops()).arg(view()->tip->text()));
                QTest::qWait(4000), at(.5, .5), w.say('b', 0, 1), QTest::qWait(60), w.say('b', 0, 0), tap({28}), tap({23}), tap({30}), tap({28}), QTest::qWait(1500), ask("I pressed keys at the lock");
                OK("until somebody there opens it", until([&] { return !stops() && !view()->tip->isVisible(); }, 60000), QString::number(stops()));
                QTest::qWait(1500), ask("Windows asks for the last time");
                OK("a question again", until([&] { return alike(before, look()) < 40; }, 25000));
                QTest::qWait(1500), ask("somebody there presses Ctrl and F3 at the question");
                OK("thrown out from there", until([&] { return !view() && !item()->open(); }, 20000) && until([&] { return !peer()["lets"].toBool(); }), item()->state);
                return bad;
            }
            if (drives == "2") { // and where somebody sits, who comes first
                auto waits = [&] { return view() && view()->facts["wait"].toBool(); };
                at(.5, .5), w.key(17, 1), QTest::qWait(300), printf("INFO holds a key, until somebody there moves the mouse\n"), fflush(stdout);
                OK("somebody uses that PC, and I wait", until(waits, 20000));
                QElapsedTimer t;
                t.start(), at(.7, .7), w.key(31, 1), QTest::qWait(60), w.key(31, 0);
                OK("for three seconds", until([&] { return view() && !waits(); }, 8000) && t.elapsed() > 2300 && t.elapsed() < 4500, QString("%1 ms").arg(t.elapsed()));
                at(.6, .6), w.key(32, 1), QTest::qWait(60), w.key(32, 0), QTest::qWait(200);
                w.key(29, 1), w.key(61, 1), QTest::qWait(60), w.key(61, 0), w.key(29, 0), QTest::qWait(800);
                OK("Ctrl and F3 of mine are only keys", view() && item()->open() && peer()["lets"].toBool());
                printf("INFO goes on, until somebody there presses Ctrl and F3\n"), fflush(stdout);
                OK("thrown out, and not by myself in again", until([&] { return !view() && !item()->open(); }, 20000) && until([&] { return !peer()["lets"].toBool(); }), item()->state);
                return bad;
            }
            for (auto p : {QPointF(.5, .5), QPointF(.1, .2), QPointF(1, 1), QPointF(0, 0), QPointF(.25, .75)}) at(p.x(), p.y());
            for (int b : {0, 1}) w.say('b', b, 1), QTest::qWait(60), w.say('b', b, 0), QTest::qWait(60);
            w.say16('w', 0, 120), QTest::qWait(100);
            for (int k : {30, 105, 69, 28}) w.key(k, 1), QTest::qWait(60), w.key(k, 0), QTest::qWait(60);
            OK("the pointer of that PC comes apart", until([&] { return view() && view()->there().shape > 0; }, 3000));
            shot(k, "windows"), w.key(17, 1), printf("INFO holds a key, until somebody there ends it\n"), fflush(stdout);
            OK("ended there", until([&] { return !view() && !item()->open(); }, 25000));
            return bad;
        }
        if (view()) view()->command('Q');
        OK("and out", until([&] { return !view() && !item()->open(); }, 5000));
        return bad;
    }
    // bob
    qint64 read_to = 0;
    QStringList notes;
    auto news = [&](const QString &like) { // what the desktop there wrote since the last time that this was asked
        QFile f(diary);
        if (f.open(QIODevice::ReadOnly) && f.seek(read_to)) { QByteArray b = f.readAll(); b.truncate(b.lastIndexOf('\n') + 1), read_to += b.size(), notes += QString::fromUtf8(b).split('\n', Qt::SkipEmptyParts); }
        return notes.contains(like);
    };
    auto forget = [&] { news(""), notes.clear(); };
    { // what a hostile friend may say of its pointer
        ScreenJob j;
        auto roll = [](int n) { return QRandomGenerator::global()->bounded(n); };
        int took = 0, large = 0;
        for (int n = 0; n < 6000; n++) {
            QByteArray b(roll(5) ? 15 + roll(400) : roll(15), 0);
            for (char &c : b) c = char(roll(roll(4) ? 6 : 256));
            if (b.size() >= 15 && n % 3) b[0] = 7, b[5] = 0, b[6] = char(1 + n % 40), b[7] = 0, b[8] = char(1 + n % 7);
            if (b.size() >= 15 && n % 3 == 2) { // one that is right
                const auto z = control::pack_points(std::vector<uint8_t>(size_t(b[6]) * size_t(b[8]) * 4, uint8_t(n)).data(), b[6] * b[8]);
                b = b.left(15) + QByteArray(reinterpret_cast<const char *>(z.data()), int(z.size()));
            }
            took += read_pointer(j, b);
            const QImage &i = j.pointer.image;
            large += i.width() > PointerMost || i.height() > PointerMost || (!i.isNull() && !i.rect().contains(j.pointer.hot));
        }
        OK("nonsense about its pointer stays nonsense", took > 1000 && took < 5500 && !large, QString("%1 of 6000 taken").arg(took));
    }
    auto view = [&]() -> RemoteView * { return k ? k->stage->first<RemoteView>() : nullptr; };
    auto picture = [&] { std::lock_guard<std::mutex> g(view()->j->lock); return view()->j->image.copy(); };
    auto age = [&]() -> qint64 {
        if (!view()) return -1;
        std::lock_guard<std::mutex> g(view()->j->lock);
        const QImage &i = view()->j->image;
        if (i.isNull()) return -1;
        quint32 t = 0;
        for (int b = 0; b < 32; b++) if (qGray(i.pixel((2 * b + 1) * i.width() / 64, i.height() / 30)) > 128) t |= 1u << b;
        return qint64(qint32(quint32(ticks()) - t));
    };
    auto mouse = [&](QEvent::Type t, double x, double y, Qt::MouseButton b = Qt::NoButton) {
        const QRectF r = view()->area();
        const QPointF at(r.x() + x * (r.width() - 1), r.y() + y * (r.height() - 1));
        QMouseEvent e(t, at, view()->mapToGlobal(at), b, t == QEvent::MouseButtonPress ? b : Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view(), &e);
    };
    auto key = [&](int code, int q, bool on, bool again = false) { QKeyEvent e(on ? QEvent::KeyPress : QEvent::KeyRelease, q, Qt::NoModifier, quint32(code + 8), 0, 0, QString(), again); QCoreApplication::sendEvent(view(), &e); };
    OK("a button of its own beside the one of the screen", k->far_->isVisible() && k->far_->isEnabled() && k->far_->toolTip() == "Ask for remote access", k->far_->toolTip());
    shot(k, "button"), k->far_->click();
    OK("asked", until([&] { return is("wait"); }) && item()->mine && !k->far_->isEnabled());
    shot(k, "waiting");
    OK("the PC of the friend opens here", until([&] { return view() && age() >= 0 && age() < 3000; }, 20000), QString("%1 ms late").arg(age()));
    if (!view()) return 1;
    OK("it says what may be used", until([&] { return view()->can() == control::All; }) && view()->facts["screens"].toArray().size() == 3);
    OK("with all the room, and the keyboard there", view()->window() == k && !k->side->isVisible() && view()->hasFocus() && FakeGrip::holds && !k->stage->first<Invited>());
    QTest::qWait(500), shot(k, "remote");
    OK("in the best quality that I chose", news("speed 60"));
    // the mouse
    mouse(QEvent::MouseMove, .5, .5);
    OK("the mouse", until([&] { return news("at 0.500 0.500"); }));
    mouse(QEvent::MouseMove, 1, 1);
    OK("up to the last corner", until([&] { return news("at 1.000 1.000"); }));
    forget(), mouse(QEvent::MouseButtonPress, .25, .5, Qt::LeftButton), mouse(QEvent::MouseButtonRelease, .25, .5, Qt::LeftButton);
    OK("a click, where the mouse is", until([&] { return news("button 0 0"); }) && notes.indexOf("at 0.250 0.500") >= 0 && notes.indexOf("at 0.250 0.500") < notes.indexOf("button 0 1"), notes.join(", "));
    forget(), mouse(QEvent::MouseButtonPress, .25, .5, Qt::LeftButton), mouse(QEvent::MouseButtonRelease, .25, .5, Qt::LeftButton), mouse(QEvent::MouseButtonDblClick, .25, .5, Qt::LeftButton), mouse(QEvent::MouseButtonRelease, .25, .5, Qt::LeftButton);
    OK("two clicks", until([&] { return news("") || notes.count("button 0 0") == 2; }) && notes.count("button 0 1") == 2, notes.join(", "));
    forget(), mouse(QEvent::MouseButtonPress, .3, .5, Qt::ForwardButton), mouse(QEvent::MouseButtonRelease, .3, .5, Qt::ForwardButton);
    OK("the fifth button", until([&] { return news("button 4 0"); }) && notes.contains("button 4 1"));
    { QWheelEvent e(QPointF(20, 20), view()->mapToGlobal(QPointF(20, 20)), {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false); QCoreApplication::sendEvent(view(), &e); }
    OK("the wheel, down", until([&] { return news("wheel 0 120"); }));
    // the keyboard
    forget(), key(30, Qt::Key_A, true), key(30, Qt::Key_A, true, true), key(30, Qt::Key_A, false, true), key(30, Qt::Key_A, false);
    OK("a key, held", until([&] { return news("key 30 0"); }) && notes == QStringList({"key 30 1", "key 30 1 again", "key 30 0"}), notes.join(", "));
    forget(), key(56, Qt::Key_Alt, true), key(15, Qt::Key_Tab, true), key(15, Qt::Key_Tab, false), key(56, Qt::Key_Alt, false), key(1, Qt::Key_Escape, true), key(1, Qt::Key_Escape, false);
    OK("Alt and Tab, and Escape, also go there", until([&] { return news("key 1 0"); }) && notes == QStringList({"key 56 1", "key 15 1", "key 15 0", "key 56 0", "key 1 1", "key 1 0"}) && view() && view()->hasFocus(), notes.join(", "));
    forget(), key(116, Qt::Key_PowerOff, true), key(116, Qt::Key_PowerOff, false), key(48, Qt::Key_B, true), key(48, Qt::Key_B, false);
    OK("the power key does not", until([&] { return news("key 48 0"); }) && notes.size() == 2, notes.join(", "));
    // held keys do not stay pressed there when the keyboard comes back
    auto three = [&](int code, int q) { key(29, Qt::Key_Control, true), key(56, Qt::Key_Alt, true), key(42, Qt::Key_Shift, true), key(code, q, true), QCoreApplication::processEvents(), QCoreApplication::processEvents(); };
    forget(), three(44, Qt::Key_Z);
    OK("three keys and Z: mouse and keyboard are here again", until([&] { return !view()->hasFocus() && news("key 29 0") && news("key 56 0") && news("key 42 0"); }) && !notes.contains("key 44 1") && !FakeGrip::holds, notes.join(", "));
    forget(), mouse(QEvent::MouseMove, .6, .6), key(30, Qt::Key_A, true), key(30, Qt::Key_A, false), QTest::qWait(150), news("");
    OK("and nothing goes there", notes.isEmpty(), notes.join(", "));
    mouse(QEvent::MouseButtonPress, .5, .5, Qt::LeftButton), mouse(QEvent::MouseButtonRelease, .5, .5, Qt::LeftButton);
    OK("a click goes back in", view()->hasFocus() && FakeGrip::holds && until([&] { return news("button 0 0"); }));
    three(33, Qt::Key_F);
    OK("F: the whole screen", until([&] { return k->isFullScreen() && view()->size() == QSize(1920, 1080); }) && view()->hasFocus(), QString("%1 x %2").arg(view()->width()).arg(view()->height()));
    QTest::qWait(500), shot(k, "remote-full"), three(33, Qt::Key_F);
    OK("and back, still there", until([&] { return !k->isFullScreen(); }) && view()->hasFocus() && FakeGrip::holds);
    // how fast it is: from the hand to the picture of the other PC
    {
        QList<qint64> l;
        for (int n = 0; n < 40; n++) {
            const double x = n % 2 ? .2 : .8;
            QElapsedTimer t;
            t.start(), mouse(QEvent::MouseMove, x, .5);
            auto lit = [&] { std::lock_guard<std::mutex> g(view()->j->lock); const QImage &i = view()->j->image; QColor q = i.pixelColor(int(i.width() * x), i.height() / 2); return q.red() > 180 && q.green() > 180 && q.blue() < 120; };
            if (until(lit, 1500)) l << t.elapsed();
            QTest::qWait(17);
        }
        std::sort(l.begin(), l.end());
        OK("from the hand to the picture", l.size() > 35 && l[l.size() / 2] < 120, l.isEmpty() ? QString("never") : QString("half under %1 ms, 9 of 10 under %2 ms").arg(l[l.size() / 2]).arg(l[l.size() * 9 / 10]));
    }
    // the pointer
    OK("the pointer looks like the one there", until([&] { return view()->cursor().shape() == Qt::BitmapCursor && !view()->cursor().pixmap().isNull(); }), QString("%1 x %2").arg(view()->cursor().pixmap().width()).arg(view()->cursor().pixmap().height()));
    say("a mover");
    OK("somebody moves the mouse there: it is seen", until([&] { std::lock_guard<std::mutex> g(view()->j->lock); return std::abs(view()->j->pointer.x - .25) < .001; }, 20000));
    QTest::qWait(500), shot(k, "remote-other");
    say("esconde"), until([&] { std::lock_guard<std::mutex> g(view()->j->lock); return !view()->j->pointer.seen; }, 20000);
    forget();
    { QElapsedTimer t; for (t.start(); t.elapsed() < 1500 && !view()->playing();) mouse(QEvent::MouseMove, .5 + t.elapsed() / 10000., .5), QTest::qWait(15); }
    OK("a game hides it: the mouse goes by steps, without a click", view()->playing() && FakeGrip::locked && view()->cursor().shape() == Qt::BlankCursor);
    OK("and nothing of Elo is over it", !view()->tab->isVisible() && !view()->bar->isVisible());
    if (FakeGrip::now) FakeGrip::now->moved(10.4, -3.2), FakeGrip::now->moved(.8, -1);
    OK("exactly as far", until([&] { news(""); int x = 0, y = 0; for (const QString &n : notes) if (n.startsWith("by ")) x += n.split(' ')[1].toInt(), y += n.split(' ')[2].toInt(); return x == 11 && y == -4; }), notes.join(", "));
    say("mostra");
    OK("the pointer is back, and so is the mouse", until([&] { return !view()->playing() && !FakeGrip::locked; }, 20000) && view()->tab->isVisible());
    // somebody at that PC does something
    view()->setFocus(), until([&] { return view()->hasFocus(); }), forget(), key(17, Qt::Key_W, true), mouse(QEvent::MouseButtonPress, .5, .5, Qt::LeftButton), until([&] { return news("key 17 1") && news("button 0 1"); });
    say("mexe");
    OK("whoever sits there does something: what I hold is let go", until([&] { return news("key 17 0") && news("button 0 0"); }));
    QElapsedTimer still;
    still.start();
    OK("it is seen that I do nothing now", until([&] { return view()->cursor().shape() == Qt::ForbiddenCursor; }, 2000) && !view()->tip->text().contains("is using that PC now"), QString("cursor %1").arg(view()->cursor().shape()));
    forget(), key(17, Qt::Key_W, false), mouse(QEvent::MouseButtonRelease, .5, .5, Qt::LeftButton), mouse(QEvent::MouseMove, .3, .3), key(30, Qt::Key_A, true), key(30, Qt::Key_A, false), QTest::qWait(300), news("");
    OK("and none of it counts there", notes.isEmpty(), notes.join(", "));
    OK("a key that does nothing says why", view()->tip->isVisible() && view()->tip->text().contains("is using that PC now"), view()->tip->text());
    shot(k, "remote-wait");
    { control::PadState q; q.on = true, q.buttons = control::PadState::B, FakePadsIn::now->news(0, q); }
    OK("a controller goes on", until([&] { return news("pad 0 1 2000 0 0 0"); }, 1000), notes.join(", "));
    OK("three seconds later it is mine again", until([&] { return view()->cursor().shape() != Qt::ForbiddenCursor; }, 5000) && still.elapsed() > 2300 && still.elapsed() < 3900 && !view()->tip->isVisible(), QString("%1 ms").arg(still.elapsed()));
    forget(), mouse(QEvent::MouseMove, .3, .3), key(30, Qt::Key_A, true), key(30, Qt::Key_A, false);
    OK("mouse and keys", until([&] { return news("at 0.300 0.300") && news("key 30 0"); }) && notes.contains("key 30 1"), notes.join(", "));
    { control::PadState q; q.on = true, FakePadsIn::now->news(0, q); }
    say("e agora"), said("segue", 30000);
    // a controller
    control::PadState p;
    p.on = true, forget(), FakePadsIn::now->news(0, p), p.buttons = control::PadState::A | control::PadState::Up, p.lx = -12345, p.lt = 200, FakePadsIn::now->news(0, p);
    OK("the controller", until([&] { return news("pad 0 1 1001 200 -12345 0"); }), notes.join(", "));
    OK("and it shakes", until([&] { return FakePadsIn::shook == (200 << 8 | 90); }), QString::number(FakePadsIn::shook, 16));
    three(44, Qt::Key_Z);
    OK("with the hands elsewhere nothing of it stays pressed", until([&] { return news("pad 0 1 0000 0 0 0"); }));
    view()->setFocus(), until([&] { return view()->hasFocus(); });
    // quality and screens
    auto choose = [&](const QString &menu, const QString &what) { // as with the mouse
        view()->options();
        QAction *a = nullptr;
        for (auto *m : view()->findChildren<QMenu *>()) if (m->title() == menu) for (auto *x : m->actions()) if (x->text().section('\t', 0, 0) == what) a = x;
        if (qEnvironmentVariableIsSet("ELO_SCREEN_SHOT")) if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) shot(m, "menu");
        if (a) a->trigger();
        while (auto *m = QApplication::activePopupWidget()) m->close();
        return !!a;
    };
    OK("another picture", choose("Picture", "720p") && until([&] { return view()->j->h == 720; }), QString("%1 x %2").arg(view()->j->w.load()).arg(view()->j->h.load()));
    OK("another speed", choose("Speed", "30 fps") && until([&] { return news("speed 30"); }) && remote::file().value("remote/fps").toInt() == 30 && until([&] { return view()->facts["fps"].toInt() == 30; }));
    // the screens of that PC: its own picture came, and the number of that one is lit
    auto number = [&](int n) { return view()->tab->each.value(n); };
    auto seen = [&](int n) {
        QElapsedTimer t;
        t.start();
        auto it = [&] { const QImage i = picture(); const QColor c = i.pixelColor(i.width() / 2, i.height() / 5); return (i.height() > i.width()) == (n == 1) && (n == 2 ? c.blue() > 90 : n ? c.green() > 70 : c.red() > 70); };
        return until(it, 4000) && until([&] { return view()->facts["screen"].toInt() == n; }) && number(n)->isChecked() ? int(t.elapsed()) : -1;
    };
    OK("a number for each screen of that PC, always in sight, in the shape of that one", view()->tab->each.size() == 3 && view()->bar->isHidden() && number(0)->isVisible() && number(1)->isVisible() && number(2)->isVisible() && number(0)->shape.width() > number(0)->shape.height() && number(1)->shape.height() > number(1)->shape.width() && number(0)->isChecked() && number(1)->accessibleName() == "Screen 2" && number(1)->toolTip().endsWith("Ctrl+Alt+Shift+2"));
    QTest::mouseClick(number(1), Qt::LeftButton);
    int ms = seen(1);
    OK("a click on 2 brings that one, upright, and the hands stay there", ms >= 0 && view()->hasFocus() && FakeGrip::holds && view()->area().height() > view()->area().width() * 1.7, QString("%1 ms, %2 x %3").arg(ms).arg(view()->area().width()).arg(view()->area().height()));
    const QPoint handle = view()->tab->mapToGlobal(QPoint());
    QTest::qWait(300), shot(k, "remote-upright"), forget(), mouse(QEvent::MouseMove, .25, .75);
    OK("the mouse goes where it points", until([&] { return news("at 0.250 0.750"); }), notes.join(", "));
    forget(), mouse(QEvent::MouseMove, -.5, .5), mouse(QEvent::MouseButtonPress, -.5, .5, Qt::LeftButton), mouse(QEvent::MouseButtonRelease, -.5, .5, Qt::LeftButton), QTest::qWait(150), news("");
    OK("beside the picture nothing is of that PC", notes.isEmpty() && view()->cursor().shape() == Qt::ArrowCursor && view()->hasFocus(), notes.join(", "));
    mouse(QEvent::MouseMove, -.02, .5), until([&] { return news("at 0.000 0.500"); }); // of two that wait only the last one goes
    mouse(QEvent::MouseButtonPress, .5, .5, Qt::LeftButton), mouse(QEvent::MouseMove, -.5, .5), mouse(QEvent::MouseButtonRelease, -.5, .5, Qt::LeftButton);
    until([&] { return news("button 0 0"); });
    for (int i = int(notes.size()) - 1; i > 0; i--) if (notes[i] == notes[i - 1]) notes.removeAt(i); // the same place may be said twice
    OK("near it that is its edge, and a drag goes on out of it", notes == QStringList({"at 0.000 0.500", "at 0.500 0.500", "button 0 1", "at 0.000 0.500", "button 0 0"}) && view()->cursor().shape() == Qt::BitmapCursor, notes.join(", "));
    forget(), three(106, Qt::Key_Right), ms = seen(2);
    OK("the numbers stay where they are", view()->tab->mapToGlobal(QPoint()) == handle && view()->width() == view()->parentWidget()->width());
    OK("three keys and an arrow: the next one", ms >= 0 && view()->tip->isVisible() && view()->tip->text() == "Screen 3", QString("%1 ms").arg(ms));
    key(106, Qt::Key_Right, true, true), key(106, Qt::Key_Right, false), key(106, Qt::Key_Right, true), key(106, Qt::Key_Right, false), ms = seen(0);
    OK("the arrow again with the three still held: after the last one the first", ms >= 0, QString("%1 ms").arg(ms));
    key(105, Qt::Key_Left, true), key(105, Qt::Key_Left, false), ms = seen(2);
    OK("and the other arrow goes back", ms >= 0, QString("%1 ms").arg(ms));
    key(3, Qt::Key_2, true), key(3, Qt::Key_2, false), ms = seen(1);
    OK("a number goes straight to that one", ms >= 0, QString("%1 ms").arg(ms));
    key(6, Qt::Key_5, true), key(6, Qt::Key_5, false), key(42, Qt::Key_Shift, false), key(56, Qt::Key_Alt, false), key(29, Qt::Key_Control, false);
    OK("that PC gets none of it, but for the three and a number that no screen has", until([&] { return news("key 29 0"); }) && notes.filter("key") == QStringList({"key 29 1", "key 56 1", "key 42 1", "key 6 1", "key 6 0", "key 42 0", "key 56 0", "key 29 0"}), notes.filter("key").join(", "));
    OK("the options have them too", choose("Screen", "Screen 1") && seen(0) >= 0);
    { // over the Internet the answer to a wish may come after the next one
        auto answer = [&](int n) { QJsonObject o = view()->facts; o["screen"] = n; { std::lock_guard<std::mutex> g(view()->j->lock); view()->j->facts = QJsonDocument(o).toJson(QJsonDocument::Compact); } view()->learn(); };
        view()->turn_to(1), view()->turn_to(2), answer(1);
        const bool stays = number(2)->isChecked();
        answer(2), answer(1);
        OK("a late answer does not take the number back, and a change on that side counts", stays && number(1)->isChecked());
        view()->turn_to(2), seen(2), answer(2);
        until([] { const qint64 end = (ticks() + 3100) % 1000; return end > 105 && end < 140; }); // the worst moment: a timer that is not precise comes up to 5 % early, to share the whole second with others
        view()->turn_to(1), view()->j->wire->say('s', 2); // as if that PC did not want to
        OK("a wish that does not come true is given up", number(1)->isChecked() && until([&] { return number(2)->isChecked(); }, 5000));
        view()->turn_to(0), seen(0);
    }
    { // it can be pushed aside at any point, and that is no click
        QWidget *w = number(1);
        const int x = view()->tab->x();
        const QPoint from = w->mapToGlobal(w->rect().center());
        auto at = [&](QEvent::Type t, int by) { const QPointF g = from + QPoint(by, 0); QMouseEvent e(t, w->mapFromGlobal(g), g, t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier); QCoreApplication::sendEvent(w, &e); };
        forget(), at(QEvent::MouseButtonPress, 0), at(QEvent::MouseMove, -50), at(QEvent::MouseMove, -120), at(QEvent::MouseButtonRelease, -120), QTest::qWait(200), news("");
        OK("pushed aside at a number: the same screen", std::abs(view()->tab->x() - x + 120) < 3 && number(0)->isChecked() && notes.filter("screen").isEmpty(), QString("from %1 to %2, %3").arg(x).arg(view()->tab->x()).arg(notes.join(", ")));
        at(QEvent::MouseButtonPress, 0), at(QEvent::MouseMove, 120), at(QEvent::MouseButtonRelease, 120);
    }
    view()->tab->click(), QTest::qWait(1100);
    OK("the bar opens under them", view()->bar->isVisible() && number(1)->isVisible() && !view()->bar->geometry().intersects(view()->tab->geometry()) && view()->info->text().contains("fps"), view()->info->text());
    shot(k, "remote-bar"), view()->tab->click();
    OK("and closes", !view()->bar->isVisible() && view()->tab->isVisible());
    // all of the way: a movement here, what a program there does with it, and the picture of that here
    for (int fps : {60, 120}) {
        view()->quality(1080, fps, 2), QTest::qWait(1200);
        std::vector<double> took;
        for (int i = 0; i < 30; i++) {
            const double x = i & 1 ? .2 : .8;
            QElapsedTimer e;
            auto there = [&] {
                std::lock_guard<std::mutex> g(view()->j->lock);
                const QImage &m = view()->j->image;
                const QColor c = m.isNull() ? QColor() : m.pixelColor(int(x * m.width()), m.height() / 2);
                return c.red() > 180 && c.green() > 180 && c.blue() < 90;
            };
            e.start(), mouse(QEvent::MouseMove, x, .5);
            while (!there() && e.elapsed() < 1000) QCoreApplication::processEvents(), QThread::usleep(200);
            took.push_back(double(e.nsecsElapsed()) / 1e6), QTest::qWait(37 + i % 5 * 9);
        }
        std::sort(took.begin(), took.end());
        OK("the hand and the eye", took[15] < 150, QString("at %1 fps a movement is seen here after %2 ms in the middle, %3 at worst").arg(fps).arg(took[15], 0, 'f', 1).arg(took.back(), 0, 'f', 1));
    }
    // fewer things
    view()->setFocus(), say("menos");
    OK("the friend takes the keyboard back", until([&] { return view()->can() == control::Mouse; }, 20000) && !FakeGrip::holds && until([&] { return news("pad 0 0 0000 0 0 0"); }));
    forget(), key(30, Qt::Key_A, true), key(30, Qt::Key_A, false), mouse(QEvent::MouseMove, .5, .5);
    OK("only the mouse counts", until([&] { return news("at 0.500 0.500"); }) && notes.filter("key").isEmpty());
    { const uint8_t b[] = {'k', 0, 30, 1}; view()->j->wire->say(b, 4), mouse(QEvent::MouseMove, .4, .5); }
    OK("whatever this side says", until([&] { return news("at 0.400 0.500"); }) && notes.filter("key").isEmpty());
    QPointer<RemoteView> same = view();
    say("telas");
    OK("the desktop there asks again: it says so", until([&] { return view()->tip->isVisible() && view()->tip->text().contains("asks for the permission again"); }, 8000), view()->tip->text());
    view()->tab->click(), view()->tab->click();
    OK("and goes on saying it", view()->tip->isVisible() && view()->tip->text().contains("asks for the permission again"));
    say("pergunta"), said("trocou", 20000), forget(), QTest::qWait(300), mouse(QEvent::MouseMove, .7, .5);
    OK("the screens there changed, and it goes on", same && same == view() && until([&] { return news("at 0.700 0.500"); }) && age() < 1500, QString("%1 ms late").arg(age()));
    OK("only one is left, and it needs no number", !view()->tip->isVisible() && until([&] { return view()->tab->each.isEmpty(); }) && view()->tab->isVisible() && view()->tab->findChildren<QAbstractButton *>().isEmpty());
    say("para");
    OK("the friend ends it: closed here, and the chat is back", until([&] { return !view(); }, 20000) && k->side->isVisible() && k->stage->isHidden() && until([&] { return k->far_->isEnabled(); }), item()->state);
    QTest::qWait(200), k->far_->click();
    OK("a no", until([&] { return is("refused"); }, 20000) && !view());
    k->far_->click();
    OK("the desktop there says no", until([&] { return count() == 3 && !item()->open(); }, 20000) && !view(), item()->state);
    OK("the friend lets me in from now on", until([&] { return peer()["lets"].toBool() && k->far_->toolTip() == "Use this PC"; }, 20000), k->far_->toolTip());
    k->far_->click();
    OK("in, without a question", until([&] { return view() && age() >= 0 && age() < 3000; }, 20000) && until([&] { return view()->can() == 3; }));
    forget(), three(106, Qt::Key_Right), key(106, Qt::Key_Right, false), key(42, Qt::Key_Shift, false), key(56, Qt::Key_Alt, false), key(29, Qt::Key_Control, false);
    OK("with one screen the arrows are of that PC", until([&] { return news("key 29 0"); }) && notes.contains("key 106 1") && notes.contains("key 106 0"), notes.join(", "));
    QTest::qWait(300), forget(), mouse(QEvent::MouseButtonPress, .5, .5, Qt::LeftButton), key(17, Qt::Key_W, true), until([&] { return news("key 17 1"); });
    three(16, Qt::Key_Q);
    OK("Q: out of it, and nothing stays pressed there", until([&] { return !view() && news("key 17 0") && news("button 0 0"); }) && until([&] { return !item()->open(); }), notes.join(", "));
    said("volte", 20000), until([&] { return k->far_->isEnabled(); }), k->far_->click();
    until([&] { return view() && age() >= 0 && view()->can() == 3; }, 20000), view() ? view()->setFocus() : void(), QTest::qWait(300), forget(), key(17, Qt::Key_W, true), until([&] { return news("key 17 1"); }), say("aqui");
    OK("thrown out with the keys for it: nothing stays pressed, and it is over here", until([&] { return news("key 17 0") && !view(); }, 20000) && until([&] { return !item()->open(); }), notes.join(", "));
    OK("I may not come in by myself any more", said("fora", 20000) && until([&] { return !peer()["lets"].toBool(); }));
    say("vi");
    OK("a desktop that only shows its screen", said("so ver", 20000) && until([&] { return peer()["lets"].toBool(); }));
    until([&] { return !view() && k->far_->isEnabled(); }), k->far_->click();
    OK("it says so", until([&] { return view() && !view()->facts.isEmpty(); }, 20000) && !view()->can() && view()->tip->text().startsWith("You can only watch"), view() ? view()->tip->text() : QString());
    if (view()) view()->close();
    OK("the end", said("fim", 30000));
    return bad;
#endif
}
