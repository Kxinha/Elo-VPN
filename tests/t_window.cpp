// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Two windows, two real services: the whole way by clicking, from creating a
// network to seeing each other online. Arguments: the two sockets.
#define ELO_TEST
#include "../src/window.cpp"
#include <QtTest>
#include <cstdio>
static int bad;
static void ok(const char *n, bool v) { bad += !v; printf("%s window: %s\n", v ? "PASS" : "FAIL", n), fflush(stdout); }
static bool until(std::function<bool()> f, int ms = 8000)
{
    QElapsedTimer t;
    for (t.start(); t.elapsed() < ms;) {
        if (f()) return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30), QThread::msleep(5);
    }
    return f();
}
template <class D> static D *dialog(Window &w)
{
    D *d = nullptr;
    until([&] {
        for (auto *q : w.findChildren<QDialog *>()) if (auto *x = dynamic_cast<D *>(q)) d = x;
        return d != nullptr;
    });
    return d;
}
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    look::dress(app);
    qputenv("ELO_SOCK", argv[1]);
    Window a;
    qputenv("ELO_SOCK", argv[2]);
    Window b;
    a.show(), b.show();
    ok("both services answer", until([&] { return a.s->now["ready"].toBool() && b.s->now["ready"].toBool(); }));
    a.create->click();
    auto *n = dialog<NameDialog>(a);
    n->e->setText("  Noite do Zé \"2\" "), n->go->click();
    auto *i = dialog<InviteDialog>(a);
    ok("invitation opens by itself, and asks for the code", i && i->one->isVisible() && !i->two->isVisible() && !i->make->isEnabled());
    if (!i) return 1;
    i->code->setText("elo-nonsense"), i->make->click();
    ok("nonsense is explained", until([&] { return i->msg->text().contains("complete"); }));
    i->code->setText(a.s->now["code"].toString()), i->make->click();
    ok("own code is explained", until([&] { return i->msg->text().contains("your own"); }));
    // Bob has a photo before anybody knows him
    QImage dot(PHOTO_SIDE, PHOTO_SIDE, QImage::Format_RGB888);
    dot.fill(Qt::red);
    b.s->send("photo set " + QByteArray(reinterpret_cast<const char *>(dot.constBits()), PHOTO_BYTES).toHex());
    ok("the photo of the friend is set", until([&] { return !b.s->now["photo"].toString().isEmpty(); }));
    b.join->click();
    auto *j = dialog<JoinDialog>(b);
    ok("the friend sees a code", until([&] { return j->mine->text().startsWith("elo-") && j->mine->text() == b.s->now["code"].toString(); }));
    j->inv->setText(j->mine->text()), j->join->click();
    ok("the code in the wrong field is explained", until([&] { return j->msg->text().contains("Invite friends"); }));
    j->send->click();
    i->code->setText("meu codigo\n" + QGuiApplication::clipboard()->text() + " valeu"), i->make->click();
    ok("the invitation comes out", until([&] { return i->two->isVisible() && i->three->isVisible() && !i->one->isVisible() && i->mine->text().startsWith("elo-"); }));
    i->his->setText(i->mine->text()), i->see->click();
    ok("own invitation is explained", until([&] { return i->msg->isVisible() && i->msg->text().contains("your own"); }));
    i->copy->click();
    j->inv->setText("vem jogar!\n" + QGuiApplication::clipboard()->text() + "\n"), j->join->click();
    ok("the friend waits, with no code to send yet", until([&] { return j->three->isVisible() && !j->two->isVisible(); }) && !j->four->isVisible());
    ok("the reply only appears when it is needed", until([&] { return j->four->isVisible() && j->rep->text().startsWith("elo-"); }, 20000) && j->since.elapsed() > 12000);
    ok("a pending invitation accepts a confirmation code", j->approval->isVisible());
    j->confirmation->setText("elo-incomplete"), j->finish->click();
    ok("a bad confirmation code keeps the request open", until([&] { return j->msg->isVisible() && j->msg->text().contains("complete"); }));
    j->confirmation->clear();
    j->copy->click();
    i->his->setText(QGuiApplication::clipboard()->text()), i->see->click();
    ok("the owner sees who it is", until([&] { return i->four->isVisible() && !i->three->isVisible() && i->name->text() == b.s->now["name"].toString(); }));
    ok("and nobody is in yet", a.s->now["peers"].toArray().isEmpty());
    if (argc > 3 && !strcmp(argv[3], "blocked")) {
        i->yes->click();
        ok("owner can confirm with just two PCs", until([&] { return i->confirmCode->isVisible(); }, 20000));
        QGuiApplication::clipboard()->clear();
        i->confirmCode->click();
        ok("copied a confirmation", until([] { return QGuiApplication::clipboard()->text().startsWith("elo-"); }));
        QPointer<JoinDialog> pending = j;
        j->confirmation->setText(QGuiApplication::clipboard()->text()), j->finish->click();
        ok("joining ends without a tunnel", until([&] {
            return (!pending || !pending->isVisible()) && b.s->now["nets"].toArray().first().toObject()["state"] == "member";
        }) && !b.s->now["peers"].toArray().first().toObject()["up"].toBool());
        // the owner has another address later on: an invitation to the same network brings it, and says so
        b.join->click();
        auto *k = dialog<JoinDialog>(b);
        if (!k) return 1;
        QString again;
        a.s->send("invite " + a.s->now["nets"].toArray().first().toObject()["id"].toString() + " " + b.s->now["code"].toString(), [&](const QString &e) { again = e.isEmpty() ? a.s->made : e; });
        ok("the owner can invite who is in already", until([&] { return again.startsWith("elo-"); }));
        k->inv->setText(again), k->join->click();
        ok("and the friend reads what that did", until([&] { return k->msg->isVisible() && k->msg->text().contains("new address"); }) && k->two->isVisible() && !k->three->isVisible());
        return bad;
    }
    ok("with the photo", until([&] { return !i->face->image.isNull() && i->face->image.pixelColor(48, 48) == Qt::red; }, 12000));
    ok("the friend knows that it arrived, and the reply goes away", until([&] { return j->how->text().contains("arrived") && !j->four->isVisible(); }));
    i->yes->click();
    ok("accepted is not connected yet", until([&] { return i->five->isVisible(); }) && i->in->text().contains("accepted") && !i->in->text().contains("is in") && !i->confirmCode->isVisible());
    QPointer<JoinDialog> jp = j;
    ok("the dialog of the friend closes alone", until([&] { return jp.isNull() || !jp->isVisible(); }, 15000));
    auto up = [](Window &w) { return w.s->now["peers"].toArray()[0].toObject()["up"].toBool(); };
    ok("both see each other", until([&] { return up(a) && up(b); }, 15000));
    ok("now the friend is in, and needs no confirmation code", until([&] { return i->in->text().contains("is in"); }) && !i->confirmCode->isVisible());
    ok("name kept", b.tree->topLevelItem(0)->data(0, Data).toJsonObject()["name"] == "Noite do Zé \"2\"");
    ok("delay measured", until([&] { return a.s->now["peers"].toArray()[0].toObject()["ms"].toInt(-1) >= 0; }));
    b.s->send("photo clear");
    QTemporaryDir dir;
    QImage sample(420, 210, QImage::Format_RGB32);
    sample.fill(Qt::blue);
    { QPainter g(&sample); g.fillRect(0, 0, 210, 210, Qt::red); }
    QString png = dir.filePath("férias.png"), jpg = dir.filePath("sample.jpg");
    ok("PNG and JPEG", sample.save(png) && sample.save(jpg) && read_photo(png).size() == sample.size() && read_photo(jpg).size() == sample.size());
    a.avatar->click();
    auto *edit = dialog<PhotoDialog>(a);
    if (!edit) return 1;
    edit->load(dir.filePath("missing.jpg"));
    ok("bad photo", !edit->save->isEnabled() && edit->msg->isVisible());
    edit->load(png), edit->zoom->setValue(200);
    QTest::mousePress(edit->crop, Qt::LeftButton, {}, QPoint(18, 92));
    QTest::mouseMove(edit->crop, QPoint(166, 92));
    QTest::mouseRelease(edit->crop, Qt::LeftButton, {}, QPoint(166, 92));
    ok("drag and zoom", edit->save->isEnabled() && edit->crop->center.x() < 170);
    edit->save->click();
    auto bobSees = [&] { return b.s->photo(b.tree->topLevelItem(0)->child(0)->data(0, Data).toJsonObject()); };
    ok("friend gets only the crop", until([&] { QImage img = bobSees(); return !img.isNull() && img == a.avatar->image && img.pixelColor(48, 48) == Qt::red && img.pixelColor(0, 0) == look::raised; }));
    auto *change = new PhotoDialog(a.s, &a);
    change->show(), change->load(jpg), change->crop->moveTo({420, 110}), change->save->click();
    ok("replace photo", until([&] { QImage img = bobSees(); return !img.isNull() && img.pixelColor(48, 48).blue() > 240; }));
    auto *cancel = new PhotoDialog(a.s, &a);
    cancel->show(), cancel->remove->click(), cancel->reject();
    ok("cancel preserves the photo", !a.avatar->image.isNull());
    auto *clear = new PhotoDialog(a.s, &a);
    clear->show(), clear->remove->click(), clear->save->click();
    ok("initials return", until([&] { return a.avatar->image.isNull() && bobSees().isNull() && b.s->now["peers"].toArray()[0].toObject()["photo"].toString().isEmpty(); }));
    QString bob = a.s->now["peers"].toArray()[0].toObject()["id"].toString();
    { // accepted, and it takes long or does not work
        qputenv("ELO_SOCK", "/nonexistent");
        Service quiet(nullptr); // no service speaks here: only what the test says
        auto is = [&](const char *hint, bool up = false) {
            QJsonObject p = a.s->now["peers"].toArray()[0].toObject();
            p["up"] = up, p["hint"] = hint, quiet.now = a.s->now, quiet.now["peers"] = QJsonArray{p}, emit quiet.changed();
        };
        InviteDialog x(&quiet, &a, a.s->now["nets"].toArray()[0].toObject()["id"].toString());
        auto offers = [&] { return x.confirmCode->isVisible() && x.still->isVisible(); };
        x.show(), is("connecting"), x.accepted(bob, "Bob");
        ok("accepted: trying, and it is soon for the confirmation code", x.in->text().contains("Connecting") && !offers());
        QCoreApplication::processEvents();
        const int small = x.height();
        x.resize(x.width(), small + 90), is("connecting");
        ok("the news of every 3 seconds do not change the size that the person chose", x.height() == small + 90);
        x.slow.start(0);
        ok("it takes long: the confirmation code is offered", until(offers, 2000) && x.in->text().contains("Connecting"));
        is("no_way");
        ok("no connection: said, and the confirmation code stays", x.in->text().contains("no connection yet") && offers());
        is("", true);
        ok("connected in the end: in, and the confirmation code goes away", x.in->text() == "Bob is in" && !offers());
        QCoreApplication::processEvents();
        ok("and leaves no empty space", x.height() == small);
        is("left");
        ok("who was in and closed Elo is not told as never connected", x.in->text() == "Bob is in" && !offers());
        x.accepted(bob, "Bob");
        ok("the next one begins from the start", !x.in->text().contains("is in"));
        qputenv("ELO_SOCK", argv[2]);
    }
    auto *fr = new FriendDialog(a.s, &a, bob);
    fr->show();
    ok("properties: addresses, version, network", until([&] { return fr->val["ip6"]->text().startsWith("fd66:e10::") && fr->val["ver"]->text() == ELO_VERSION && fr->val["nets"]->text() == "Noite do Zé \"2\"" && fr->val["shake"]->text().endsWith("ago"); }));
    auto ports = [&] { return fr->val["ports"]->text() == QString("Local %1  ·  Remote %2").arg(a.s->now["port"].toInt()).arg(b.s->now["port"].toInt()); };
    ok("properties: UDP method, live ports and technical help", ports() && fr->val["method"]->text().contains("UDP") && fr->how->isVisible() && fr->how->accessibleDescription().contains("WireGuard"));
    fr->how->click();
    ok("properties: question mark explains NAT", QToolTip::text().contains("NAT"));
    QToolTip::hideText();
    fr->connection({{"via", "bridge"}, {"bridge", "Ana"}}, true);
    ok("properties: relay has no direct ports", fr->val["ports"]->text() == "—" && fr->how->toolTip().contains("no direct port"));
    fr->connection({{"via", "IPv4"}}, true);
    ok("properties: older service has no guessed method", fr->val["method"]->text() == "—" && fr->how->isHidden());
    { // without a direct way: through whom, why, and what would open one
        const QJsonObject real = a.s->now;
        auto shows = [&](const QJsonObject &he, const QJsonObject &me = {}) { // the state of the service, with this friend in another place
            QJsonObject o = real, p = real["peers"].toArray()[0].toObject();
            for (const char *k : {"method", "localPort", "remotePort", "observedPort", "mapping"}) p.remove(k);
            for (auto k = he.begin(); k != he.end(); ++k) p[k.key()] = k.value();
            o["v6"] = false, o["router"] = QJsonObject{{"want", true}, {"door", "silent"}};
            for (auto k = me.begin(); k != me.end(); ++k) o[k.key()] = k.value();
            o["peers"] = QJsonArray{p}, a.s->now = o, emit a.s->changed();
        };
        auto line = [&](const char *k) { QLabel *l = fr->val.value(k); return l && l->isVisible() ? l->text() : QString(); };
        auto help = [&] { for (auto *w : fr->findChildren<QWidget *>()) if (auto *h = dynamic_cast<Hint *>(w); h && h != fr->how && h != fr->inet && h->isVisible()) return h->accessibleDescription(); return QString(); };
        auto tip = [&] { return QTextDocumentFragment::fromHtml(a.tree->topLevelItem(0)->child(0)->toolTip(0)).toPlainText(); };
        auto dots = [&](std::function<bool(QColor)> is) {
            QImage g = a.tree->viewport()->grab(a.tree->visualItemRect(a.tree->topLevelItem(0)->child(0))).toImage();
            int n = 0;
            for (int y = 0; y < g.height(); y++) for (int x = 0; x < g.width(); x++) n += is(g.pixelColor(x, y));
            return n;
        };
        // the border of a letter has a few points of any colour, the dot has about fifty
        auto green = [&] { return dots([](QColor c) { return c.green() > 180 && c.red() < 100; }); };
        auto yellow = [&] { return dots([](QColor c) { return c.red() > 200 && c.green() > 150 && c.blue() < 110; }); };
        const QJsonArray ways{"ipv6", "punch", "tcp"};
        const QJsonObject relay{{"via", "bridge"}, {"bridge", "Ana"}, {"method", "relay"}, {"tried", ways}};
        auto down = [&](const char *hint, bool six, const char *nat = "easy") { return QJsonObject{{"up", false}, {"via", ""}, {"ms", -1}, {"hint", hint}, {"net6", six}, {"nat", nat}, {"tried", ways}}; };
        ok("direct: a green dot, and nothing to explain", green() > 20 && yellow() < 10 && line("why").isEmpty() && help().isEmpty());
        const int plain = fr->height();
        shows(relay, {{"port", 25612}}); // the text has this port too
        ok("relay: a yellow dot, not the green one", yellow() > 20 && green() < 10);
        QLabel *why = fr->val["why"];
        ok("Properties grows, and nothing of the reason is cut", fr->height() > plain && why->height() >= why->heightForWidth(why->width()));
        ok("relay: whose Internet, and that no port answered", line("via").contains("Internet of Ana") && line("why").contains("No direct method worked") && line("why").contains("No port answered"));
        ok("relay: the ways that were tried, and no other", help().contains("IPv6") && help().contains("hole punching") && help().contains("TCP") && !help().contains("256 UDP"));
        QJsonObject other = relay;
        other["answered"] = true, shows(other);
        ok("relay: a port that answered is not denied", line("why").contains("A port answered") && !help().contains("No port"));
        other = relay, other.remove("tried"), shows(other);
        ok("relay: an older service says nothing about ports", !line("why").isEmpty() && !line("why").contains("ort answered") && !help().contains("ort answered"));
        shows(down("no_way", true));
        ok("no connection: said below the name, and why", fr->sub->text() == "Could not connect" && line("why").contains("open on the other PC") && line("why").contains("no port answered"));
        ok("what opens a direct way comes first, the relay last", help().contains("Only your side does not have it") && help().indexOf("IPv6") >= 0 && help().indexOf("UPnP") > help().indexOf("IPv6") && help().indexOf("relay") > help().indexOf("UPnP"));
        ok("the list explains it like Properties", !tip().isEmpty() && tip() == help());
        shows(down("no_way", false), {{"v6", true}});
        ok("the side without IPv6 is the friend", help().contains("Only your friend does not have it"));
        shows(down("no_way", true), {{"v6", true}});
        ok("nobody is told to turn on the IPv6 that is there", !help().contains("both routers") && help().contains("UPnP"));
        shows(down("no_way", false), {{"router", QJsonObject{{"want", true}, {"door", "open"}}}});
        ok("nor to open a port that is open", !help().contains("UPnP") && help().contains("both routers"));
        shows(down("no_way", true), {{"v6", true}, {"router", QJsonObject{{"want", true}, {"door", "open"}}}});
        ok("with both of them there, something blocks", help().contains("firewall"));
        ok("two homes: nothing about the Wi-Fi of one", !help().contains("Wi-Fi"));
        other = down("no_way", false), other["tried"] = QJsonArray{"lan", "punch"}, shows(other);
        ok("the same house: the Wi-Fi that keeps them apart comes first", help().indexOf("Wi-Fi") >= 0 && help().indexOf("Wi-Fi") < help().indexOf("IPv6"));
        shows(down("no_way", true), {{"udp", false}});
        ok("UDP blocked here: that is what to solve", help().contains("Your network blocks UDP") && !help().contains("UPnP"));
        shows(down("no_way", true, "noudp"));
        ok("UDP blocked over there", help().contains("The network of your friend blocks UDP") && !help().contains("UPnP"));
        shows(down("both_hard", false, "hard"));
        ok("two hard NATs: why, and the relay last too", line("why").contains("change ports") && help().contains("public IP") && help().indexOf("IPv6") >= 0 && help().indexOf("relay") > help().indexOf("IPv6") && tip() == help());
        for (const char *h : {"waiting", "connecting", "left"}) {
            shows(down(h, true));
            ok("offline or still trying: no reason is made up", line("why").isEmpty() && help().isEmpty() && tip().isEmpty());
        }
        // the line Internet: this friend, this PC, what comes of both, and the terms
        auto net = [&] { return fr->inet->isVisible() ? fr->inet->accessibleDescription() : QString(); };
        auto direct = [&](const char *via, bool six, const char *nat) { return QJsonObject{{"up", true}, {"via", via}, {"net6", six}, {"nat", nat}, {"name", "Bob <b>"}}; };
        auto mine = [](bool six, const char *nat, bool udp = true) { return QJsonObject{{"ready", true}, {"v6", six}, {"nat", nat}, {"udp", udp}}; };
        shows(direct("IPv4", false, "easy"), mine(true, "easy"));
        ok("Internet: both PCs, with the name as it was written", net().contains("You") && net().contains("Bob <b>") && net().contains("does not have it") && net().contains("has it"));
        ok("Internet: who lacks IPv6, and that easy usually works", net().contains("Your friend does not have IPv6") && net().contains("usually works"));
        ok("Internet: every term is there", net().contains("No IPv6:") && net().contains("NAT:") && net().contains("Easy NAT:") && net().contains("Hard NAT:") && net().contains("UDP blocked:") && net().contains("fd66"));
        fr->inet->click();
        ok("Internet: the question mark opens it", QToolTip::text() == fr->inet->toolTip());
        QToolTip::hideText();
        shows(direct("IPv4", true, "easy"), mine(false, "easy"));
        ok("Internet: the side without IPv6 is mine", net().contains("You do not have IPv6") && !net().contains("Your friend does not have IPv6"));
        shows(direct("IPv4", false, "hard"), mine(false, "none"));
        ok("Internet: one hard NAT, and my public IPv4", net().contains("Neither of you has IPv6") && net().contains("one side has a hard NAT") && net().contains("public IPv4"));
        shows(direct("IPv6", true, "hard"), mine(true, "hard"));
        ok("Internet: IPv6 on both comes first, two hard NATs are the worst", net().contains("You both have IPv6") && net().contains("the worst case"));
        shows(direct("TCP", false, "easy"), mine(false, "easy", false));
        ok("Internet: UDP blocked here", net().contains("UDP blocked on one side") && !net().contains("usually works"));
        shows(direct("TCP", false, "noudp"), mine(false, "easy"));
        ok("Internet: UDP blocked over there", net().contains("UDP blocked on one side") && !net().contains("usually works"));
        shows(direct("LAN", false, "hard"), mine(false, "hard"));
        ok("Internet: one house, none of it matters", net().contains("same local network") && !net().contains("the worst case"));
        shows(direct("IPv4", false, "easy"), {{"ready", false}, {"nat", ""}});
        ok("Internet: nothing is made up before my network is known", net().contains("still checking your network") && !net().contains("usually works"));
        ok("Internet: a friend that is here has fresh data", !net().contains("the last that Elo received"));
        shows(down("waiting", false), mine(false, "easy"));
        ok("Internet: of who is away, the data is the last one", net().contains("the last that Elo received"));
        shows(direct("IPv4", false, ""), mine(false, "easy"));
        ok("Internet: nothing known, no question mark", fr->val["inet"]->text() == "—" && fr->inet->isHidden());
        a.s->now = real, emit a.s->changed();
        ok("direct again: the green dot is back", green() > 20 && yellow() < 10 && line("why").isEmpty() && fr->height() == plain);
    }
    fr->fill();
    fr->cp["ip6"]->click();
    ok("properties: copy", QGuiApplication::clipboard()->text() == b.s->now["ip6"].toString() && !b.s->now["ip6"].toString().isEmpty());
    ok("properties: speed", until([&] { return fr->val["speed"]->text().contains("/s"); }));
    auto *pi = new PingDialog(a.s, fr, bob);
    pi->show();
    ok("ping answers each second", until([&] { return pi->got >= 3; }, 5000) && !pi->gone && pi->most < 1000 && pi->low->text().endsWith(" ms"));
    b.power->click();
    ok("ping says when the friend leaves", until([&] { return pi->msg->isVisible(); }, 6000));
    ok("properties: path cleared when offline", fr->val["ports"]->text() == "—" && fr->how->isHidden());
    b.power->click();
    ok("ping goes on when the friend is back", until([&, n = pi->got] { return pi->got > n + 1 && !pi->msg->isVisible(); }, 20000));
    ok("properties: ports return on reconnect", ports() && fr->how->isVisible());
    pi->close(), fr->close(), i->close();
    {
        QString id = a.s->now["peers"].toArray()[0].toObject()["id"].toString();
        QRect r = a.tree->visualItemRect(a.tree->topLevelItem(0)->child(0));
        QGuiApplication::clipboard()->setText("something of mine");
        QTest::mouseClick(a.tree->viewport(), Qt::LeftButton, {}, r.center()), QTest::mouseDClick(a.tree->viewport(), Qt::LeftButton, {}, r.center());
        ok("a double click opens the chat, and copies nothing", until([&] { auto w = a.chats->windows.value(id); return w && w->isVisible(); }) && QGuiApplication::clipboard()->text() == "something of mine");
        if (auto w = a.chats->windows.value(id)) w->close();
        auto green = [&] {
            QImage shown = a.tree->viewport()->grab(r).toImage();
            int n = 0;
            for (int y = 0; y < shown.height(); y++) for (int x = 0; x < shown.width(); x++) n += shown.pixelColor(x, y) == look::online;
            return n;
        };
        ok("the dot of who is online is green", green() > 10 && look::online.green() > 180 && look::online.red() < 100);
    }
    { // opened again from the menu: what is over the window comes to the front with it
        a.gear->click();
        QPointer<QDialog> d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QPointer<QDialog> over = new QDialog(d);
        over->setAttribute(Qt::WA_DeleteOnClose), over->open(), to_front(&a), QCoreApplication::processEvents();
        ok("the dialogs stay when the window comes to the front", d && over && a.isVisible() && d->isVisible() && over->isVisible() && d->windowModality() == Qt::WindowModal && QApplication::activeModalWidget() == over);
        over->close(), QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete), QCoreApplication::processEvents();
        ok("and wait for an answer in the same order", !over && d && QApplication::activeModalWidget() == d);
        d->close(), QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete), QCoreApplication::processEvents();
        ok("the window answers after them", !d && !QApplication::activeModalWidget() && a.isVisible());
    }
    auto *st = new Settings(a.s, a.u, &a);
    st->show();
    {
        QTabBar *bar = st->tabs->tabBar();
        QSet<int> tall;
        bool whole = true;
        for (int i = 0; i < Settings::Pages; i++) {
            st->tabs->setCurrentIndex(i), QCoreApplication::processEvents(), tall << st->height();
            auto *roll = static_cast<QScrollArea *>(st->tabs->widget(i));
            whole = whole && roll->verticalScrollBar()->maximum() == 0;
        }
        ok("six tabs of the same height, short enough for a small notebook", st->tabs->count() == 6 && tall.size() == 1 && st->height() <= 500);
        ok("nothing is cut in any tab", whole);
        auto told = [&](const char *k) { return a.s->now["tell"].toObject()[k].toBool(); };
        ok("the notices are on from the start", st->arrives->isChecked() && st->joins->isChecked() && st->arrival->isChecked());
        st->arrives->click(), st->joins->click(), st->arrival->click();
        ok("each one can be turned off", until([&] { return !told("online") && !told("joined") && !st->arrives->isChecked() && !st->joins->isChecked(); }) && !sounds::on(Chime::Online) && sounds::on(Chime::Message) && sounds::on(Chime::Ringing));
        st->arrives->click(), st->joins->click(), st->arrival->click();
        ok("and on again", until([&] { return told("online") && told("joined"); }) && sounds::on(Chime::Online));
        struct Browser : QTextBrowser {
            QStringList seen;
            void doSetSource(const QUrl &u, QTextDocument::ResourceType) override { seen << u.toString(); }
        } web;
        QDesktopServices::setUrlHandler("https", &web, "setSource");
        ok("About names the owner", [&] { for (auto *l : st->pages[Settings::About]->findChildren<QLabel *>()) if (l->text() == "Kxinha" && l->isVisible()) return true; return false; }());
        st->github->click(), st->gitlab->click();
        ok("the buttons open the pages of the owner", web.seen == QStringList{"https://github.com/Kxinha", "https://gitlab.com/kxinha"});
        QDesktopServices::unsetUrlHandler("https");
        a.u->state = Updater::Unreachable, emit a.u->changed();
        ok("About says which Elo this is, and what the sites say", st->upstate->text().contains(ELO_VERSION) && st->upstate->text().contains("not an official") && st->upstate->text().contains("no answer"));
        a.u->state = Updater::Idle, emit a.u->changed();
        QTest::keyClick(bar, Qt::Key_Left);
        ok("the arrows change the tab", st->tabs->currentIndex() == (PluginRun::can() ? Settings::Extra : Settings::Direct));
        st->tabs->setCurrentIndex(Settings::General), st->go("nonsense", {}, st->unnamed);
        ok("a problem with the name is told beside the name", until([&] { return st->unnamed->isVisible() && !st->msg->isVisible(); }));
        st->unnamed->hide(), st->fit(), st->tabs->setCurrentIndex(Settings::Direct);
        QJsonObject was = a.s->now, wide = was;
        wide["v6"] = true, wide["router"] = QJsonObject{{"want", true}, {"door", "open"}}, wide["port"] = 65535, wide["ready"] = true, a.s->now = wide, emit a.s->changed(), QCoreApplication::processEvents();
        ok("the window grows when the line of the network does", st->net->height() > st->net->fontMetrics().height() * 3 / 2 && static_cast<QScrollArea *>(st->tabs->currentWidget())->verticalScrollBar()->maximum() == 0);
        for (const char *d : {"inside", "refused", "silent"}) {
            wide["router"] = QJsonObject{{"want", true}, {"door", d}}, a.s->now = wide, emit a.s->changed(), QCoreApplication::processEvents();
            ok("the router says no, and the person reads why", !st->net->text().contains("router") && st->door_says->text() == Settings::doors(d) && st->height() <= 500);
        }
        a.s->now = was, emit a.s->changed();
        ok("the port in the router is wanted from the start", st->door->isChecked());
        st->door->click();
        ok("a friend reached through the router", way(QJsonObject{{"via", "router"}}).contains("router") && way(QJsonObject{{"via", "LAN"}}) == "local network");
        ok("and can be turned off", until([&] { return a.s->now["router"].toObject()["door"] == "off" && !st->door->isChecked(); }));
        st->door->click();
        ok("and on again", until([&] { return a.s->now["router"].toObject()["want"].toBool() && st->door->isChecked(); }));
    }
    auto told = [&](const char *what, bool on) { return until([&] { return b.s->now["peers"].toArray()[0].toObject()[what].toBool() == on; }); };
    ok("introducing friends is on from the start, and the friend knows", st->help->isChecked() && told("meets", true));
    st->help->click();
    ok("the switch turns it off", told("meets", false) && until([&] { return !st->help->isChecked(); }));
    st->help->click();
    ok("and on", told("meets", true) && until([&] { return st->help->isChecked(); }));
    {
        auto open = [&]() -> SureDialog * { for (auto *w : st->findChildren<QDialog *>()) if (auto *q = dynamic_cast<SureDialog *>(w)) return q; return nullptr; };
        auto asks = [&] { return until([&] { return open() && open()->isVisible(); }) ? open() : nullptr; };
        auto press = [](SureDialog *q, const char *name) { for (auto *w : q->findChildren<QPushButton *>()) if (w->text() == name) w->click(); };
        ok("lending the Internet is off from the start", !st->relay->isChecked() && st->most_row->isHidden() && !a.s->now["carry"].toBool());
        st->relay->click();
        auto *q = asks();
        ok("the switch only asks, with a warning", q && !st->relay->isChecked() && !a.s->now["carry"].toBool() && [&] { for (auto *l : q->findChildren<QLabel *>()) if (l->text().contains("YOUR INTERNET")) return true; return false; }());
        ok("Enter does not accept by accident", q && q->focusWidget() && qobject_cast<QPushButton *>(q->focusWidget())->text() == "Deny");
        if (QString d = qEnvironmentVariable("ELO_RELAY"); q && !d.isEmpty()) q->grab().save(d);
        if (q) press(q, "Deny");
        ok("Deny: nothing changes", until([&] { return !open(); }) && !st->relay->isChecked() && !a.s->now["carry"].toBool());
        st->relay->click();
        if ((q = asks())) press(q, "Accept");
        ok("Accept: on, and the friend knows", told("carry", true) && until([&] { return st->relay->isChecked() && !st->most_row->isHidden(); }));
        st->most->setCurrentIndex(st->most->findData(10)), emit st->most->activated(st->most->currentIndex());
        ok("and with the limit it still fits a small notebook", st->height() <= 500);
        ok("the limit is kept by the service", until([&] { return a.s->now["carry_max"].toInt() == 10; }));
        until([&] { return !open(); }), st->relay->click();
        ok("off again without a question", told("carry", false) && until([&] { return !st->relay->isChecked() && st->most_row->isHidden(); }) && !open());
        auto tip = [] { for (auto *w : QApplication::topLevelWidgets()) if (w->inherits("QTipLabel") && w->isVisible()) return static_cast<QLabel *>(w); return static_cast<QLabel *>(nullptr); };
        st->tabs->setCurrentIndex(Settings::Direct), QCoreApplication::processEvents();
        QEnterEvent in(QPointF(9, 9), QPointF(9, 9), QPointF(st->why_help->mapToGlobal(QPoint(9, 9))));
        QCoreApplication::sendEvent(st->why_help, &in);
        ok("the question mark explains it", until([&] { return tip() && tip()->text().contains("Is it safe?"); }));
        if (QString d = qEnvironmentVariable("ELO_TIP"); !d.isEmpty() && tip()) tip()->grab().save(d);
        QEvent out(QEvent::Leave);
        QCoreApplication::sendEvent(st->why_help, &out);
        ok("and goes away with the mouse", until([&] { return !tip(); }));
        QTest::mouseClick(st->why_help, Qt::LeftButton);
        ok("a click shows it too", until([&] { return !!tip(); }));
        for (auto *w : {st->why_relay, st->why_door}) {
            QToolTip::hideText(), until([&] { return !tip(); }), QTest::mouseClick(w, Qt::LeftButton);
            ok("every option about connecting has its question mark", w->isVisible() && until([&] { return tip() && tip()->text() == w->toolTip() && tip()->text().contains("Is it safe?"); }));
        }
        QToolTip::hideText(), st->tabs->setCurrentIndex(Settings::Network), st->activateWindow(); // no window manager here gives it back after the question
        ok("automatic downloads start off, below games", st->downloads->isVisible() && !st->downloads->isChecked() && st->downloads->mapTo(st, QPoint()).y() > st->lan->mapTo(st, QPoint()).y());
        auto off = [&] { return !st->downloads->isChecked() && !Chats::auto_since(a.s->now["id"].toString()); };
        st->downloads->click();
        q = asks();
        ok("the warning comes before granting permission", q && off() && [&] { for (auto *l : q->findChildren<QLabel *>()) if (l->text().contains("without warning") && l->text().contains("groups")) return true; return false; }());
        auto *focus = q ? qobject_cast<QPushButton *>(q->focusWidget()) : nullptr;
        ok("Cancel has focus", focus && focus->text() == "Cancel");
        if (q) press(q, "Cancel");
        ok("Cancel leaves downloads off", until([&] { return !open(); }) && off());
        st->downloads->click();
        if ((q = asks())) press(q, "Enable");
        ok("the choice stays when settings reopen", st->downloads->isChecked() && Settings(a.s, a.u, &a).downloads->isChecked());
        ok("a new installation starts off even in the same user account", !Settings(b.s, b.u, &b).downloads->isChecked());
        until([&] { return !open(); });
        st->downloads->click();
        ok("back to asking without another dialog", off() && !open());
        st->downloads->click();
        ok("enabling again requires confirmation", (q = asks()) && off());
        if (q) QTest::keyClick(q, Qt::Key_Escape);
        ok("Escape leaves downloads off", until([&] { return !open(); }) && off());
        st->activateWindow();
    }
    st->port->setText("25565"), st->add->click();
    ok("port allowed", until([&] { return st->list->count() == 1; }));
    auto row = [&](const char *t) { return until([&] { return st->list->count() == 1 && st->list->item(0)->text() == t; }); };
    ok("TCP and UDP together without choosing", row("TCP + UDP   25565"));
    st->list->setCurrentRow(0), st->del->click();
    ok("one click removes both", until([&] { return st->list->count() == 0; }));
    st->proto->g->button(2)->click(), st->port->setText("7777 - 7778"), QTest::keyClick(st->port, Qt::Key_Return);
    ok("only UDP", row("UDP   7777-7778"));
    ok("the choice stays", st->proto->g->checkedId() == 2);
    st->proto->g->button(1)->click(), st->port->setText("7777-7778"), st->add->click();
    ok("TCP joins the same line", row("TCP + UDP   7777-7778"));
    st->proto->g->button(0)->click(), st->port->setText("80 81;82,  90 – 95"), st->add->click();
    ok("several at once", until([&] { return st->list->count() == 5 && st->list->item(4)->text() == "TCP + UDP   90-95"; }) && st->port->text().isEmpty());
    st->list->setCurrentRow(4), st->list->setFocus(), QTest::keyClick(st->list, Qt::Key_Delete);
    ok("Delete key", until([&] { return st->list->count() == 4; }));
    st->port->setText("99999"), st->add->click();
    ok("bad port explained", until([&] { return st->msg->text().contains("65535"); }));
    QTest::keyClick(st->port, Qt::Key_Backspace);
    ok("the error goes away on typing", !st->msg->isVisible());
    st->close();
    { // a newer version is out: the window is only the update
        QPointer<QDialog> over = new Settings(a.s, a.u, &a);
        over->setAttribute(Qt::WA_DeleteOnClose), over->setModal(true), over->open();
        auto page = [&] { return a.pages->currentWidget() == a.update && a.update->isVisible() && !a.home->isVisible() && !a.gear->isVisible() && !a.power->isVisible(); };
        auto off = [&] { return a.home->isVisible() && a.gear->isVisible() && !a.update->isVisible(); };
        ok("no update page without a newer version", off() && over->isVisible());
        a.u->state = Updater::Found, a.u->version = "9.9.9", a.u->notes = "First <b>change</b>.\nAnd another one.", emit a.u->changed();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete), QCoreApplication::processEvents();
        ok("a newer version takes the place of everything", page() && !over);
        ok("with both versions, and what changed, as it was written", a.update->sub->text().contains("9.9.9") && a.update->sub->text().contains(ELO_VERSION) && a.update->notes->toPlainText().split('\n', Qt::SkipEmptyParts) == a.u->notes.split('\n') && a.update->go->text() == "Update now");
        struct Browser : QTextBrowser {
            QStringList seen;
            void doSetSource(const QUrl &u, QTextDocument::ResourceType) override { seen << u.toString(); }
        } web;
        QDesktopServices::setUrlHandler("https", &web, "setSource");
        QTest::mouseClick(a.update->site, Qt::LeftButton);
        ok("and the page of the project", web.seen == QStringList{"https://github.com/Kxinha/Elo-VPN"});
        QDesktopServices::unsetUrlHandler("https");
        QTest::keyClick(&a, Qt::Key_Escape), a.close(), a.show();
        ok("there is no way around it", page());
        a.u->state = Updater::Failed, a.u->trouble = "It did not work.", emit a.u->changed();
        ok("a problem is told there, and it can be tried again", page() && a.update->step->text() == "It did not work." && a.update->go->isEnabled() && a.update->go->text() == "Try again");
        a.u->state = Updater::Working, a.u->step = "Downloading…", emit a.u->changed();
        ok("nothing to click while it works", page() && a.update->bar->isVisible() && !a.update->go->isVisible());
        QSize was = a.size();
        a.resize(a.minimumSize()), a.u->state = Updater::Found, emit a.u->changed(), QCoreApplication::processEvents();
        ok("it fits the smallest window", page() && a.rect().contains(a.update->go->mapTo(&a, a.update->go->rect().bottomRight())) && a.rect().contains(a.update->site->mapTo(&a, a.update->site->rect().bottomRight())) && a.update->notes->height() >= 30);
        a.resize(was), a.u->state = Updater::Latest, a.u->version = ELO_VERSION, a.u->notes.clear(), emit a.u->changed();
        ok("the sites took it back: the window is there again", off());
        const QJsonObject now = a.s->now;
        QJsonObject o = now;
        o["must"] = "9.9.9", o["closes"] = 61, a.s->now = o, emit a.s->changed();
        ok("the word of the service is enough, and it says for how long the network stays", page() && a.update->open->isVisible() && a.update->open->text().contains("2 minutes") && a.update->sub->text().contains("9.9.9"));
        o["closes"] = 0, o["on"] = false, a.s->now = o, emit a.s->changed();
        ok("then it is closed", page() && a.update->open->text().contains("closed"));
        o = now, o["version"] = "9.9.9", a.s->now = o, emit a.s->changed();
        ok("installed in another way: the window only has to open again", page() && a.update->title->text().contains("was updated") && a.update->go->text() == "Open again" && a.update->go->isEnabled());
        a.s->now = now, emit a.s->changed();
        ok("and all is as before", off());
        const QJsonObject me{{"official", true}}, old{{"up", false}, {"hint", "old_elo"}}, other{{"up", false}, {"hint", "other_elo"}};
        ok("a friend with another Elo is not just offline", why("old_elo", me) != why("left", me) && reason(me, old).contains("newest official") && no_direct(me, old).contains("github.com/Kxinha/Elo-VPN") && reason(me, other) != reason({}, other) && reason(me, {{"up", true}, {"hint", ""}, {"via", "IPv6"}}).isEmpty());
    }
    b.power->click();
    ok("disconnect", until([&] { return !b.s->now["on"].toBool() && !up(a); }));
    b.power->click();
    ok("connect again", until([&] { return up(a) && up(b); }, 20000));
    { // all that a right click on a network has: nothing there turns off only that one
        auto orders = [](Window &w) {
            QStringList l;
            QTimer::singleShot(200, &w, [&] {
                auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                for (QAction *x : m ? m->actions() : QList<QAction *>()) if (!x->isSeparator()) l << x->text();
                if (m) m->close();
            });
            w.menu(w.tree->visualItemRect(w.tree->topLevelItem(0)).center());
            return l;
        };
        auto group = [](Window &w) { return w.s->now["nets"].toArray()[0].toObject()["group"].toObject()["can"].toInt() == 1; };
        until([&] { return group(a) && group(b); });
        const QStringList both{"Group chat…", "Call the group", "Turn off notices"};
        ok("the menu of a network that is mine", orders(a) == both + QStringList{"Invite friends…", "Rename…", "Cancel sent invitations", "Delete network…"});
        ok("and of one that is not", orders(b) == both + QStringList{"Leave network…"});
    }
    {
        auto choose = [&](const char *what) {
            bool found = false;
            QTimer::singleShot(200, &b, [&] {
                auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                for (QAction *x : m ? m->actions() : QList<QAction *>()) if (x->text() == what) x->trigger(), found = true;
                if (m) m->close();
            });
            b.menu(b.tree->visualItemRect(b.tree->topLevelItem(0)).center());
            return found;
        };
        auto mute = [&] { return b.tree->topLevelItem(0)->data(0, Data).toJsonObject()["mute"].toBool(); };
        ok("no notices of this network", choose("Turn off notices") && until([&] { return mute(); }));
        ok("and notices again", choose("Turn on notices") && until([&] { return !mute(); }));
    }
    a.order("leave " + a.s->now["nets"].toArray()[0].toObject()["id"].toString());
    ok("deleted network", until([&] { return a.s->now["nets"].toArray().isEmpty() && b.s->now["nets"].toArray()[0].toObject()["state"] == "out"; }));
    { // the order of the networks: of the person, on this PC
        auto names = [](Window &w) { QStringList l; for (int i = 0; i < w.tree->topLevelItemCount(); i++) l << w.tree->topLevelItem(i)->data(0, Data).toJsonObject()["name"].toString(); return l.join(' '); };
        auto id_of = [&](const char *n) { for (const auto &x : a.s->now["nets"].toArray()) if (x.toObject()["name"] == n) return x.toObject()["id"].toString(); return QString(); };
        for (const char *n : {"Um", "Dois", "Tres"}) a.order(QString("create ") + n), until([&] { return !id_of(n).isEmpty(); });
        ok("as they were made", until([&] { return names(a) == "Um Dois Tres"; }));
        a.shift(id_of("Tres"), -1);
        ok("one goes up, and stays marked", names(a) == "Um Tres Dois" && a.tree->currentItem() == a.tree->topLevelItem(1));
        a.shift(id_of("Tres"), -1), a.shift(id_of("Tres"), -1), a.shift(id_of("Dois"), 1);
        ok("not beyond the ends", names(a) == "Tres Um Dois");
        a.shift(id_of("Um"), 1), a.order("create Quatro");
        ok("a new one comes last", until([&] { return names(a) == "Tres Dois Um Quatro"; }));
        qputenv("ELO_SOCK", argv[1]);
        Window again;
        again.show();
        ok("and the order is kept", until([&] { return names(again) == "Tres Dois Um Quatro"; }));
        a.order("leave " + id_of("Dois"));
        ok("one leaves, the others stay", until([&] { return names(a) == "Tres Um Quatro"; }));
    }
    return bad;
}
