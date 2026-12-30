// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tab of the plugins and what they do in a call: tests/plugins.sh runs it
#define ELO_TEST
#include "../src/window.cpp"
#include <QtTest>
#include <cstdio>
static int bad;
static bool check(const char *name, bool v)
{
    printf("%s plugins: %s\n", v ? "PASS" : "FAIL", name), fflush(stdout);
    bad += !v;
    return v;
}
static bool until(std::function<bool()> ok, int ms = 9000)
{
    QElapsedTimer t;
    for (t.start(); !ok() && t.elapsed() < ms;) QTest::qWait(10);
    return ok();
}
template <class T> static T *in(QWidget *w) // the classes of the window have no names for Qt
{
    for (auto *c : w->findChildren<QWidget *>()) if (auto *t = dynamic_cast<T *>(c)) return t;
    return nullptr;
}
static QStringList children() // the plugins that run now
{
    QProcess p;
    p.start("ps", {"-o", "args=", "--ppid", QString::number(QCoreApplication::applicationPid())}), p.waitForFinished();
    return QString::fromUtf8(p.readAll()).split('\n').filter("/elo/plugins/");
}
static int run(QApplication &app, char **argv)
{
    pt = qEnvironmentVariable("SHOT_LANG") != "en", look::dress(app);
    const QString web = argv[1];
    auto site = [&](const QString &n) { qputenv("ELO_PLUGINS_URL", (web + "/" + n + "/").toUtf8()); };
    auto asked = [&] { QFile f(argv[2]); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList{"?"}; };
    auto shot = [](QWidget *w, const char *n) { if (qEnvironmentVariableIsSet("SHOT")) QTest::qWait(200), w->grab().save(qEnvironmentVariable("SHOT") + "/" + n + ".png"); };
    Window w;
    if (!PluginRun::can()) {
        Settings st(w.s, w.u, &w);
        check("unsupported system keeps the tab hidden", !st.tabs->isTabVisible(Settings::Extra) && !plugins_voice());
        return !!bad;
    }
    auto &p = Plugins::all();
    auto *st = new Settings(w.s, w.u, &w);
    auto *page = in<PluginsPage>(st);
    if (!check("no audio hook without consent", !plugins_voice())) return 1;
    site("good"), st->show();
    QSet<int> tall;
    for (int i = 0; i < st->tabs->count(); i++) st->tabs->setCurrentIndex(i), QTest::qWait(30), tall << st->height();
    check("six tabs of the same height, short enough for a small notebook", st->tabs->count() == 6 && tall.size() == 1 && *tall.begin() <= 500);
    st->tabs->setCurrentIndex(Settings::Alerts), st->tabs->setCurrentIndex(Settings::Extra), QTest::qWait(300);
    check("the warning comes first, and nobody is asked for anything", page->accept->isVisible() && page->deny->isVisible() && !page->shop->isVisible() && asked().isEmpty());
    shot(st, "plugins-1");
    page->deny->click(), QTest::qWait(200);
    check("a no goes back, and nothing is asked", st->tabs->currentIndex() == 0 && !Plugins::accepted() && asked().isEmpty());
    st->tabs->setCurrentIndex(Settings::Extra);
    check("the next time it is there again", page->accept->isVisible());
    page->accept->click();
    if (!check("a yes gets the list", until([&] { return p.state == Plugins::Listed; }) && p.listed.size() == 7 && page->shop->isVisible())) return 1;
    check("the signed page sets the headings and order", p.tab.size() == 2 && p.tab[0].title == T("Voice calls", "Chamadas de voz") && p.tab[0].ids == QStringList{"louder-voice"});
    check("only the list, and no program", asked() == QStringList{"/good/SHA256SUMS", "/good/SHA256SUMS.sig", "/good/catalog.json"} && p.here.isEmpty());
    auto card = [&](const QString &id) { return page->findChild<QWidget *>(id); };
    auto flip = [&](const QString &id) { in<Switch>(card(id))->click(); QTest::qWait(20); };
    check("all of them are off", [&] { for (const QString &id : p.listed.keys()) if (in<Switch>(card(id))->isChecked()) return false; return true; }());
    shot(st, "plugins-2");

    constexpr int n = VoiceAudio::Samples;
    auto call = [&](const std::function<void(int16_t *)> &f, int pieces) { // how much of a noise is left, and how long the slowest piece took
        double sent = 0, left = 0;
        qint64 worst = 0;
        for (int i = 0; i < pieces; i++) {
            int16_t v[n];
            for (int16_t &x : v) x = int16_t(QRandomGenerator::global()->bounded(-3000, 3000)), i >= pieces / 2 ? sent += double(x) * x : 0;
            QElapsedTimer t;
            t.start(), f(v), worst = qMax(worst, t.nsecsElapsed() / 1000);
            if (i >= pieces / 2) for (int16_t x : v) left += double(x) * x;
            QTest::qWait(1);
        }
        return std::pair{left / sent, worst};
    };
    flip("louder-voice");
    check("turned on, it is downloaded", until([&] { return p.on("louder-voice"); }) && asked().size() == 4 && asked().last().startsWith("/good/louder-voice-1.0.0-"));
    check("nothing runs without a call", children().isEmpty());
    {
        auto f = plugins_voice();
        check("it runs in a call", until([&] { return children().size() == 1; }));
        auto [left, worst] = call(f, 200);
        check("the microphone passes through it", left > 5 && left < 7);
        printf("     %.1f times the energy, the slowest piece took %.2f ms\n", left, double(worst) / 1000);
        flip("louder-voice"), QTest::qWait(50);
        const double plain = call(f, 20).first;
        check("turned off in the call, the voice is as it was", plain > .99 && plain < 1.01);
        flip("louder-voice"), QTest::qWait(50);
        check("and on again", call(f, 200).first > 5);
        auto *gear = in<Glyph>(card("louder-voice"));
        gear->click();
        auto *d = in<PluginDialog>(page);
        check("the settings of the plugin", d && in<Pick>(d));
        shot(d, "plugins-3");
        in<Pick>(d)->g->button(0)->click(), d->accept();
        const double little = call(f, 200).first;
        check("a setting works at once, in the call", little > 2 && little < 2.5 && Plugins::file().value("louder-voice/set/more") == "little");
    }
    check("it ends with the call", until([&] { return children().isEmpty(); }));
    auto path = [&](bool with) { // from one microphone to the speaker of the other PC
        VoiceAudio a, b;
        if (with) a.through(plugins_voice());
        a.microphone(true);
        double sum = 0;
        for (int i = 0; i < 80; i++) {
            int16_t v[n];
            for (int k = 0; k < n; k++) v[k] = int16_t(3000 * std::sin((i * n + k) * .2));
            a.capture(v, n);
            for (VoiceAudio::Packet k; a.read(k);) b.receive(k);
            b.play(v, n), QTest::qWait(2);
            if (i > 50) for (int16_t x : v) sum += double(x) * x;
        }
        return sum;
    };
    const double with = path(true), without = path(false);
    check("through the whole path of a call", without > 0 && with / without > 1.8 && with / without < 2.7);
    flip("louder-voice"), flip("nosy");
    until([&] { return p.on("nosy"); });
    {
        auto f = plugins_voice();
        until([&] { return p.notes.contains("nosy"); });
        const QStringList l = p.notes["nosy"].split('|');
        printf("     it could: %s\n", qPrintable(p.notes["nosy"]));
        check("a plugin has its own folder and threads", l.size() == 3 && l[0].trimmed() == "own-folder threads");
        check("and nothing of the user, of the desktop or of other programs", l.size() == 3 && l[1].trimmed().isEmpty());
        check("without \"network\", no Internet", l.size() == 3 && l[2].trimmed().isEmpty());
    }
    flip("nosy"), flip("nosy-online");
    auto *sure = in<SureDialog>(page);
    check("one with network asks once more", sure && !p.coming.contains("nosy-online"));
    shot(sure, "plugins-4");
    if (!sure) return 1;
    const int beforeCancel = int(asked().size());
    sure->reject(), QTest::qWait(40);
    check("declining network access downloads nothing", !p.on("nosy-online") && asked().size() == beforeCancel);
    flip("nosy-online");
    sure = in<SureDialog>(page);
    if (!sure) return 1;
    sure->findChildren<QPushButton *>().last()->click();
    until([&] { return p.on("nosy-online"); });
    {
        auto f = plugins_voice();
        until([&] { return p.notes.contains("nosy-online"); });
        const QStringList l = p.notes["nosy-online"].split('|');
        printf("     it could: %s\n", qPrintable(p.notes["nosy-online"]));
        check("with \"network\" the Internet, and still nothing else", l.size() == 3 && l[1].trimmed().isEmpty() && l[2].trimmed() == "internet");
    }
    flip("nosy-online"), flip("slow");
    until([&] { return p.on("slow"); });
    {
        auto f = plugins_voice();
        auto [left, worst] = call(f, 70);
        check("one that is late never holds the voice", left > .99 && worst < 15000 && until([&] { return p.trouble.contains("slow"); }));
        check("and is left out of the call", call(f, 10).second < 1000);
    }
    flip("slow"), flip("crash");
    until([&] { return p.on("crash"); });
    {
        auto f = plugins_voice();
        check("one that breaks does not break the call", call(f, 20).first > .99 && until([&] { return p.trouble.contains("crash"); }));
        shot(st, "plugins-5");
    }
    flip("crash"), flip("deaf");
    until([&] { return p.on("deaf"); });
    { auto f = plugins_voice(); until([&] { return !children().isEmpty(); }); }
    check("one that does not want to end is ended", until([&] { return children().isEmpty(); }));
    flip("deaf");
    { // the kind that talks to friends; between PCs: part plugin_windows of lab2.py
        auto question = [&](bool yes) { // and its text
            auto *d = in<SureDialog>(page);
            if (!d) return QString();
            QString s;
            for (auto *l : d->findChildren<QLabel *>()) s += l->text() + "\n";
            if (yes) shot(d, "plugins-friends-1");
            auto b = d->findChildren<QPushButton *>();
            (yes ? b.last() : b.first())->click(), QTest::qWait(50);
            return s;
        };
        auto says = [&](const QString &t) { for (auto *l : card("talk")->findChildren<QLabel *>()) if (l->text().contains(t)) return true; return false; };
        check("talking to friends is off by default", !Plugins::channel() && !page->channel->isChecked());
        flip("talk");
        check("a plugin that talks to friends asks once more", question(true).contains(PluginsPage::uses(p.listed["talk"])));
        check("on, it waits for the switch of all of them", until([&] { return p.on("talk"); }) && children().isEmpty() && says(pt ? "Esperando a chave" : "Waiting for the switch"));
        page->channel->click();
        check("a no leaves the switch off", !question(false).isEmpty() && !Plugins::channel() && !page->channel->isChecked() && children().isEmpty());
        page->channel->click(), question(true);
        check("a yes starts it, without a call", Plugins::channel() && page->channel->isChecked() && until([&] { return children().size() == 1 && p.notes["talk"] == "alone"; }));
        check("it is no part of a call", [&] { auto f = plugins_voice(); return children().size() == 1; }());
        check("nobody is there", p.with("talk").isEmpty() && says(pt ? "Nenhum amigo" : "No friend"));
        page->roll->ensureWidgetVisible(card("talk")), shot(st, "plugins-friends-2");
        page->channel->click();
        check("off again at once, and the plugin ends", !in<SureDialog>(page) && !Plugins::channel() && until([&] { return children().isEmpty(); }) && p.on("talk") && !p.notes.contains("talk"));
        page->channel->click(), question(true);
        check("and on", until([&] { return children().size() == 1; }));
        flip("talk");
        check("turned off, it ends", until([&] { return children().isEmpty(); }));
        p.remove("talk");
    }

    auto mirrors = [&](const QString &first, const QString &second) {
        qputenv("ELO_PLUGINS_URL", (web + "/" + first + "/|" + web + "/" + second + "/").toUtf8());
    };
    mirrors("forged", "good"), p.ask(w.u);
    check("a valid mirror can supply the signed page", until([&] { return p.state == Plugins::Listed; }) && asked().last() == "/good/catalog.json");
    p.remove("slow"), mirrors("changed", "good"), flip("slow");
    check("the second mirror can supply the exact program", until([&] { return p.on("slow"); }) && asked().last().startsWith("/good/slow-"));
    p.remove("slow"), site("changed"), flip("slow");
    check("a program that was changed on the way is not installed", until([&] { return p.trouble.contains("slow"); }) && !p.here.contains("slow"));
    for (const char *s : {"forged", "stranger"}) {
        site(s), p.ask(w.u);
        check(s[0] == 'f' ? "a list that was changed is not used" : "a list signed by another key is not used", until([&] { return p.state != Plugins::Asking; }) && p.state == Plugins::NotSigned && page->again->isVisible());
    }
    site("nowhere"), p.ask(w.u);
    check("offline can still opt out", until([&] { return p.state == Plugins::Unreachable; }) && page->forget->isVisible() && p.tab.isEmpty() && p.listed.isEmpty());
    shot(st, "plugins-offline");
    p.turn(w.u, "crash", true), site("next"), p.ask(w.u);
    check("one that was taken back is turned off", until([&] { return p.state == Plugins::Listed; }) && !p.on("crash") && !in<Switch>(card("crash"))->isEnabled());
    check("a newer version is offered, and not taken by itself", p.update("louder-voice") && p.here["louder-voice"]["version"] == "1.0.0");
    shot(st, "plugins-6");
    auto *updateCard = card("louder-voice");
    for (auto *b : updateCard->findChildren<QPushButton *>()) if (b->text().contains("1.0.1")) b->click();
    check("the newer one, with the settings of before", until([&] { return p.here["louder-voice"]["version"] == "1.0.1"; }) && Plugins::file().value("louder-voice/set/more") == "little");
    check("updating a disabled plugin leaves it disabled", !p.on("louder-voice"));
    p.turn(w.u, "louder-voice", true);
    { auto f = plugins_voice(); check("and it works", call(f, 200).first > 2); }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/elo/plugins";
    check("nothing is left of the older one", QDir(dir + "/louder-voice").entryList(QDir::Files).size() == 2);
    {
        const QDir files(argv[3]);
        auto from = [&](const char *n) { return files.filePath(QString(n) + ".eloplugin"); };
        auto answer = [&](bool yes) { // the question in front, and its text
            auto *d = in<SureDialog>(page);
            if (!d) return QString();
            QString s;
            for (auto *l : d->findChildren<QLabel *>()) s += l->text() + "\n";
            if (yes) shot(d, "plugins-7");
            auto b = d->findChildren<QPushButton *>();
            (yes ? b.last() : b.first())->click(), QTest::qWait(50);
            return s;
        };
        check("import is off by default", !p.developer() && page->addFile->isHidden() && !p.open(from("old")).wrong.isEmpty());
        page->developer->click();
        check("declining developer mode keeps import off", !answer(false).isEmpty() && !p.developer() && page->addFile->isHidden());
        page->developer->click(), answer(true);
        if (!check("developer mode exposes import", p.developer() && page->addFile->isVisible())) return 1;
        check("a file does not take the place of one from the project", !p.open(from("louder-voice")).wrong.isEmpty() && p.here["louder-voice"]["version"] == "1.0.1");
        check("nor bring back one that was taken back", !p.open(from("crash")).wrong.isEmpty());
        p.remove("nosy");
        QStringList took;
        for (const QString &n : files.entryList({"bad-*"})) if (auto x = p.open(files.filePath(n)); x.wrong.isEmpty() || p.add(x)) took << n;
        if (!took.isEmpty()) printf("     took %s\n", qPrintable(took.join(' ')));
        check("damaged and dishonest files are refused", files.entryList({"bad-*"}).size() == 28 && took.isEmpty() && !p.here.contains("local.nosy"));
        page->add(from("bad-changed"));
        check("and it says so", answer(false).contains(pt ? "Não foi adicionado" : "It was not added"));
        page->add(from("old"));
        const QString said = answer(false);
        check("a good one asks first, with its permissions and a warning", said.contains(pt ? "não tem assinatura" : "unsigned file") && said.contains(PluginsPage::uses(p.listed["nosy"])) && !p.here.contains("local.nosy"));
        page->add(from("old")), answer(true);
        if (!check("added, it is off", p.here["local.nosy"]["version"] == "0.9.0" && !p.on("local.nosy") && !in<Switch>(card("local.nosy"))->isChecked())) return 1;
        check("the list says where it came from", [&] { for (auto *l : card("local.nosy")->findChildren<QLabel *>()) if (l->text().contains(pt ? "sem a assinatura do projeto" : "not signed by the project")) return true; return false; }());
        check("the one of the project does not take its place", !p.update("local.nosy") && Plugins::newer(p.listed["nosy"], p.here["local.nosy"]));
        flip("local.nosy");
        shot(st, "plugins-8");
        {
            auto f = plugins_voice();
            check("it runs, as closed in as the others", until([&] { return p.notes["local.nosy"] == "own-folder threads | |"; }));
            auto pending = p.open(from("newer"));
            page->developer->click();
            p.turn(w.u, "local.nosy", true);
            check("developer mode off stops local plugins only", !p.on("local.nosy") && !p.add(pending) &&
                  !in<Switch>(card("local.nosy"))->isEnabled() && p.on("louder-voice") &&
                  until([&] { return children().size() == 1 && children().first().contains("/louder-voice/"); }));
        }
        page->developer->click(), answer(true);
        check("a new opt-in does not restart a local program", !p.on("local.nosy") && p.developer());
        flip("local.nosy");
        page->add(from("newer")), answer(true);
        check("a newer file takes the place of the older one, and is off", p.here["local.nosy"]["version"] == "0.9.1" && !p.on("local.nosy") && QDir(dir + "/local.nosy").entryList(QDir::Files).size() == 2);
    }
    site("good"), p.ask(w.u);
    check("a list older than the last one is not used", until([&] { return p.state == Plugins::Old; }));
    {
        const QString name = dir + "/louder-voice/" + Plugins::program(p.here["louder-voice"]);
        QFile f(name);
        if (!f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner) || !f.open(QIODevice::Append)) return 1;
        f.write("x"), f.close();
        auto g = plugins_voice();
        check("one that was changed on this PC does not start", p.trouble.contains("louder-voice") && children().isEmpty());
    }
    const int before = int(asked().size());
    p.forget(), st->tabs->setCurrentIndex(0), st->tabs->setCurrentIndex(Settings::Extra), QTest::qWait(200);
    check("Remove all leaves nothing, and asks again", QDir(dir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty() && !Plugins::accepted() && !Plugins::file().contains("developer") && !Plugins::file().contains("channel") && page->accept->isVisible() && asked().size() == before);
    site("next"), page->accept->click(), page->forget->click(), QTest::qWait(300);
    check("opt out cancels pending page", p.state == Plugins::Idle && p.tab.isEmpty() && !Plugins::accepted());
    page->accept->click();
    if (!check("a new yes can reload", until([&] { return p.state == Plugins::Listed; }))) return 1;
    p.get(w.u, "louder-voice"), page->forget->click(), QTest::qWait(300);
    check("opt out during installation leaves no program", !Plugins::accepted() && p.here.isEmpty() && p.coming.isEmpty() && !QDir(dir).exists() && !plugins_voice());
    site("sample"), page->accept->click();
    if (!check("the sample alone has one section", until([&] { return p.state == Plugins::Listed; }) && p.tab.size() == 1 && p.listed.size() == 1)) return 1;
    shot(st, "catalog");
    page->forget->click();
    printf(bad ? "%d failed\n" : "plugins ok\n", bad);
    return !!bad;
}
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTimer::singleShot(0, &app, [&] { app.exit(run(app, argv)); });
    return app.exec();
}
