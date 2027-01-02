// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The chat window of one PC, used for real: t_chat SOCKET ROLE FOLDER
// "ana" writes and offers files, "bob" answers. Each one runs in the network
// of its own PC, since the files go from one window to the other.
#define ELO_TEST
#include "../src/window.cpp"
#include <QtTest>
#include <cstdio>
static int bad;
static void ok(const char *n, bool v, const QString &x = {}) { bad += !v; printf("%s chat: %s%s\n", v ? "PASS" : "FAIL", n, x.isEmpty() ? "" : ("  " + x).toUtf8().constData()), fflush(stdout); }
// first what is true, then what to say about it
#define OK(n, v, ...) do { bool v_ = (v); ok(n, v_, ##__VA_ARGS__); } while (0)
static bool until(std::function<bool()> f, int ms = 8000)
{
    QElapsedTimer t;
    for (t.start(); t.elapsed() < ms;) {
        if (f()) return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20), QThread::msleep(2);
    }
    return f();
}
static void enable_downloads(Settings &set)
{
    set.downloads->click();
    for (auto *q : set.findChildren<QDialog *>()) if (dynamic_cast<SureDialog *>(q) && q->isVisible())
        for (auto *b : q->findChildren<QPushButton *>()) if (b->text() == "Enable") b->click();
    ok("automatic downloads enabled after the warning", set.downloads->isChecked());
}
static QByteArray sum(const QString &p)
{
    QFile f(p);
    QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray();
}
static QString make(const QString &p, qint64 n)
{
    QFile f(p);
    QByteArray b(1 << 20, 0);
    if (!f.open(QIODevice::WriteOnly)) return p;
    for (qint64 k; n > 0; n -= k) QRandomGenerator::global()->generate(reinterpret_cast<quint32 *>(b.data()), reinterpret_cast<quint32 *>(b.data() + b.size())), k = f.write(b.constData(), qMin<qint64>(n, b.size()));
    return p;
}
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    bool ana = !strcmp(argv[2], "ana");
    QString d = argv[3];
    qputenv("ELO_SOCK", argv[1]);
    QStandardPaths::setTestModeEnabled(true);
    Window w;
    w.show();
    Chats &c = *w.chats;
    Chats::file().setValue("files/ask", false), Chats::file().setValue("files/folder", d + "/got"); // made when needed
    auto peer = [&] { return w.s->now["peers"].toArray().at(0).toObject(); };
    if (!until([&] { return peer()["chat"].toBool(); }, 20000)) return ok("the friend has the chat", false), 1;
    QString id = peer()["id"].toString();
    c.show(id);
    ChatWindow *k = c.windows[id];
    auto file = [&](const QString &n) { ItemP r; for (const ItemP &i : c.all[id]) if (i->file == n) r = i; return r; };
    auto is = [&](const QString &n, const char *st) { ItemP i = file(n); return i && i->state == st; };
    auto count = [&](bool mine) { int n = 0; for (const ItemP &i : c.all[id]) n += i->mine == mine && i->file.isEmpty(); return n; };
    if (!ana) { // says yes to all but "no…", and stops "stop…" half way
        QSet<QString> seen;
        QElapsedTimer t;
        for (t.start(); t.elapsed() < 90000;) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5), QThread::msleep(1);
            for (const ItemP &i : QList<ItemP>(c.all[id])) {
                auto *b = dynamic_cast<FileBubble *>(k->shown.value(i->key));
                if (!i->mine && i->text == "tchau") return ok("nothing half written is left", QDir(d + "/got").entryList({"*.part"}, QDir::Files).isEmpty(), QDir(d + "/got").entryList(QDir::Files).join(' ')), bad;
                if (!i->mine && i->text.startsWith("off") && !seen.contains(i->key)) seen << i->key, w.order("off"), QTimer::singleShot(1200, &w, [&] { w.order("on"); });
                if (!i->mine && i->text == "auto" && !seen.contains(i->key)) {
                    seen << i->key;
                    Chats::file().setValue("files/ask", true);
                    Settings set(w.s, w.u, &w);
                    enable_downloads(set);
                    make(d + "/got/auto.txt", 1);
                    k->pen->setPlainText("pronto"), k->go->click();
                }
                if (i->file == "auto.txt") {
                    if (i->state == "done" && !seen.contains(i->key)) {
                        seen << i->key;
                        ok("automatic download without a save dialog", !k->findChild<QFileDialog *>() && i->place() == d + "/got/auto (2).txt");
                        Settings set(w.s, w.u, &w);
                        set.downloads->click();
                        ok("manual save preference preserved", Chats::ask() && !Chats::auto_since(w.s->now["id"].toString()));
                        Chats::file().setValue("files/ask", false);
                        k->pen->setPlainText("manual"), k->go->click();
                    }
                    continue; // no click on Accept
                }
                if (b && i->file.startsWith("ask") && i->state == "wait" && !i->job) { // the question where to save
                    Chats::file().setValue("files/ask", true);
                    if (auto *q = k->findChild<QFileDialog *>()) {
                        if (seen.contains(i->key)) continue;
                        seen << i->key, ok("asks where to save, with the name filled in", q->selectedFiles().value(0).endsWith("/ask.txt"), q->selectedFiles().value(0));
                        QDir().mkpath(d + "/got/other"), q->findChild<QLineEdit *>("fileNameEdit")->setText(d + "/got/other/chosen.txt"), static_cast<QDialog *>(q)->accept(), Chats::file().setValue("files/ask", false);
                    } else b->yes->click();
                    continue;
                }
                if (b && i->state == "wait" && !i->job) (i->file.startsWith("no") ? b->no : b->yes)->click(); // again, if this side is not connected yet
                if (b && i->file.startsWith("stop") && i->state == "going" && i->job && i->job->done > i->size / 5) b->no->click();
                if (!i->mine && i->text == "responde" && !seen.contains(i->key)) seen << i->key, k->pen->setPlainText("oi! 😄"), QTest::keyClick(k->pen, Qt::Key_Return);
            }
        }
        return 1;
    }
    QString got = d + "/got/";
    k->pen->insertPlainText("primeira linha"), QTest::keyClick(k->pen, Qt::Key_Return, Qt::ShiftModifier), k->pen->insertPlainText("\\segunda\\n \"linha\"");
    QTest::keyClick(k->pen, Qt::Key_Return);
    OK("Enter sends, Shift+Enter is a new line", k->pen->toPlainText().isEmpty() && until([&] { return count(true) == 1 && c.all[id][0]->state == "sent"; }) && c.all[id][0]->text == "primeira linha\n\\segunda\\n \"linha\"", c.all[id].value(0) ? c.all[id][0]->text : QString());
    k->pen->setPlainText("responde"), k->go->click();
    OK("the answer comes", until([&] { return count(false) == 1; }) && c.all[id].last()->text == "oi! 😄");
    QString longer;
    for (int i = 0; i < 400; i++) longer += QString("palavra%1é ").arg(i);
    k->pen->setPlainText(longer), k->go->click();
    OK("a long text goes whole, in parts", until([&] { return count(true) == 2 + ChatWindow::pieces(longer.trimmed()).size(); }) && ChatWindow::pieces(longer.trimmed()).join(' ') == longer.trimmed(), QString::number(count(true) - 2) + " parts");
    OK("nothing but emoji in one piece", ChatWindow::pieces(QString::fromUtf8("👨‍👩‍👧").repeated(200)).join("") == QString::fromUtf8("👨‍👩‍👧").repeated(200));
    qint64 size = qEnvironmentVariableIsSet("MB") ? qEnvironmentVariableIntValue("MB") * 1048576ll : 120 << 20;
    QString big = make(d + "/big.tar.gz", size + 12345);
    QElapsedTimer t;
    t.start(), k->offer({big});
    OK("a large file arrives", until([&] { return is("big.tar.gz", "done"); }, 40000), QString("%1 MB/s").arg(double(size) / 1e3 / double(qMax<qint64>(1, t.elapsed())), 0, 'f', 0));
    OK("the same, bit by bit", sum(big) == sum(got + "big.tar.gz") && !sum(big).isEmpty());
    QFile::resize(big, 1000), k->offer({big, make(d + "/empty.txt", 0)});
    OK("two at once, one of them empty", until([&] { return is("big.tar.gz", "done") && is("empty.txt", "done"); }, 10000) && QFileInfo::exists(got + "empty.txt"));
    OK("the one that was there is not replaced", QFileInfo(got + "big.tar.gz").size() == size + 12345 && sum(got + "big (2).tar.gz") == sum(big));
    k->offer({make(d + "/no.txt", 10)});
    OK("refused", until([&] { return is("no.txt", "refused"); }) && !QFileInfo::exists(got + "no.txt"));
    k->offer({make(d + "/ask.txt", 777)});
    OK("saved where the friend chose", until([&] { return is("ask.txt", "done"); }) && sum(got + "other/chosen.txt") == sum(d + "/ask.txt"));
    k->pen->setPlainText("auto"), k->go->click();
    auto heard = [&](const char *t) { for (const ItemP &i : c.all[id]) if (!i->mine && i->text == t) return true; return false; };
    OK("the receiver turned on automatic downloads", until([&] { return heard("pronto"); }));
    k->offer({make(d + "/auto.txt", 4096)});
    OK("downloaded automatically without replacing a file", until([&] { return heard("manual") && is("auto.txt", "done"); }) && QFileInfo(got + "auto.txt").size() == 1 && sum(got + "auto (2).txt") == sum(d + "/auto.txt"));
    k->offer({make(d + "/cancel.bin", size)});
    OK("cancelled by who sends", until([&] { return is("cancel.bin", "going") && file("cancel.bin")->job && file("cancel.bin")->job->done > size / 10; }) && (static_cast<FileBubble *>(k->shown[file("cancel.bin")->key])->no->click(), until([&] { return is("cancel.bin", "cancelled"); })));
    k->offer({make(d + "/stop.bin", size)});
    OK("cancelled by who receives", until([&] { return is("stop.bin", "cancelled") || is("stop.bin", "failed"); }, 15000), file("stop.bin")->state);
    k->offer({make(d + "/changed.bin", 5000)}), QFile::resize(d + "/changed.bin", 4000);
    OK("changed after it was offered", until([&] { return is("changed.bin", "failed"); }) && file("changed.bin")->why.contains("changed"), file("changed.bin")->why);
    k->offer({d});
    OK("a folder is explained", k->toast->isVisible() && k->toast->text().contains("folder"));
    k->offer({make(d + "/" + QString("comprido").repeated(26) + ".zip", 3000)});
    OK("a very long name", until([&] { return c.all[id].last()->state == "done"; }) && c.all[id].last()->file.endsWith(".zip"), QString::number(c.all[id].last()->file.toUtf8().size()) + " bytes");
    k->offer({make(d + "/lost.bin", size)}), k->pen->setPlainText("off"), k->go->click();
    OK("the friend disconnects in the middle", until([&] { return is("lost.bin", "failed") || is("lost.bin", "cancelled"); }, 15000), file("lost.bin") ? file("lost.bin")->state : QString("not even offered"));
    OK("and nothing can be written", until([&] { return !k->pen->isEnabled() && !k->clip->isEnabled(); }), k->pen->placeholderText());
    OK("until the friend is back", until([&] { return k->pen->isEnabled(); }, 20000));
    OK("no file is still open", !c.busy());
    k->close(), QTest::qWait(50);
    OK("the chat closes and opens again with all of it", c.windows.isEmpty() && (c.show(id), c.windows[id]->shown.size() == c.all[id].size()));
    bool gone = false;
    c.bye = [&] { gone = true; };
    make(d + "/last.bin", size);
    until([&] { if (!file("last.bin")) c.windows[id]->offer({d + "/last.bin"}), QTest::qWait(300); return !!file("last.bin"); }, 15000);
    OK("all windows closed, the file goes on", until([&] { return is("last.bin", "going"); }) && (w.close(), c.windows[id]->close(), QTest::qWait(30), c.no_window(), !gone && is("last.bin", "going")));
    OK("and Elo ends after it", until([&] { return gone; }, 20000) && is("last.bin", "done") && sum(got + "last.bin") == sum(d + "/last.bin"), QString("%1 %2 %3 %4").arg(gone).arg(c.closed).arg(c.busy()).arg(file("last.bin")->state));
    w.show(), c.show(id);
    c.windows[id]->pen->setPlainText("tchau"), c.windows[id]->go->click(), until([&] { return c.all[id].last()->state == "sent"; });
    return bad;
}
