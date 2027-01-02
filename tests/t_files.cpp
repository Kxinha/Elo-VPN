// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files for a whole network, and what is seen of them in the chat, with three
// windows in three PCs: t_files SOCKET ROLE FOLDER SAMPLES. "ana" offers,
// "bob" takes all, "cid" only what is wanted.
#define main t_chat_main
#include "t_chat.cpp"
#undef main
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString me = argv[2], d = argv[3], from = argv[4];
    const bool ana = me == "ana", bob = me == "bob";
    qputenv("ELO_SOCK", argv[1]), QStandardPaths::setTestModeEnabled(true), app.setQuitOnLastWindowClosed(false);
    look::dress(app);
    Window w;
    w.show();
    Chats &c = *w.chats;
    Chats::file().setValue("files/ask", false), Chats::file().setValue("files/folder", d + "/got"), Chats::file().setValue("media/show", true);
    auto net = [&] { return w.s->now["nets"].toArray().at(0).toObject(); };
    if (!until([&] { return net()["group"].toObject()["can"].toInt() == 2; }, 20000)) return ok("all three can", false), 1;
    const QString id = net()["id"].toString();
    c.show(id);
    auto *k = static_cast<GroupWindow *>(c.rooms.value(id));
    auto file = [&](const QString &n) { ItemP r; for (const ItemP &i : c.groups[id]) if (i->file == n) r = i; return r; };
    auto is = [&](const QString &n, const char *st) { ItemP i = file(n); return i && i->state == st; };
    auto bubble = [&](const QString &n) { ItemP i = file(n); return i ? dynamic_cast<FileBubble *>(k->shown.value(i->key)) : nullptr; };
    auto shows = [&](const QString &n) { auto *b = bubble(n); return b && b->view && b->i->media->known && !b->holder->isHidden(); };
    auto said = [&](const QString &t) { for (const ItemP &i : c.groups[id]) if (!i->mine && i->text == t) return true; return false; };
    auto say = [&](const QString &t) { k->pen->setPlainText(t), QTest::keyClick(k->pen, Qt::Key_Return); };
    auto name = [&](const char *t) { return (me + ": " + t).toUtf8(); };
    auto shot = [&](QWidget *x, const char *n) { if (qEnvironmentVariableIsSet("ELO_SCREEN_SHOT")) x->grab().save(qEnvironmentVariable("ELO_SCREEN_SHOT") + "/" + me + "-" + n + ".png"); };
#define DO(n, x, ...) do { bool v_ = (x); ok(name(n).constData(), v_, ##__VA_ARGS__); } while (0)
    auto peer = [&](const char *n) { for (const auto &p : w.s->now["peers"].toArray()) if (p.toObject()["name"] == n) return p.toObject()["id"].toString(); return QString(); };
    if (ana) {
        QFile::copy(from + "/h264.mp4", d + "/filme.mp4"), QFile::copy(from + "/photo.jpg", d + "/foto.jpg"), QFile::copy(from + "/tone.mp3", d + "/som.mp3");
        QFile::copy(from + "/tone.opus", d + "/voice-0m05s.opus"); // a voice message of 0.23.0, and a sound that is damaged
        { QFile f(d + "/voice-0m03s.opus"); if (f.open(QIODevice::WriteOnly)) f.write(QByteArray("OggS") + QByteArray(3000, 'x')); }
        make(d + "/doc.bin", 5 << 20), make(d + "/big.bin", 80 << 20), make(d + "/late.bin", 3 << 20);
        DO("the group has a clip", k->clip->isVisible() && k->clip->isEnabled());
        QMimeData m;
        m.setUrls({QUrl::fromLocalFile(d + "/filme.mp4"), QUrl::fromLocalFile(d + "/foto.jpg")}), k->pen->insertFromMimeData(&m); // Ctrl+V
        DO("pasted files wait above the text", k->basket->all.size() == 2 && k->basket->isVisible() && k->go->isEnabled() && !file("foto.jpg")); shot(k, "basket");
        QTest::keyClick(k->pen, Qt::Key_Return);
        DO("both are offered to the two friends", until([&] { return is("filme.mp4", "sent") && is("foto.jpg", "sent"); }) && file("filme.mp4")->reach == 2, bubble("filme.mp4") ? bubble("filme.mp4")->sub->text() : QString());
        DO("who sends sees them too", until([&] { return shows("filme.mp4") && shows("foto.jpg"); }));
        DO("a video waits for a click", bubble("filme.mp4")->view && !bubble("filme.mp4")->view->playing);
        k->offer({d + "/som.mp3", d + "/voice-0m05s.opus", d + "/voice-0m03s.opus", d + "/doc.bin", d + "/big.bin"});
        DO("it is told who has it", until([&] { return file("filme.mp4")->got == 1 && file("foto.jpg")->got == 2; }, 20000), bubble("filme.mp4")->sub->text() + " | " + bubble("foto.jpg")->sub->text());
        DO("the large one, stopped once and asked again", until([&] { return file("big.bin")->got == 1 && file("big.bin")->sends.empty(); }, 30000), bubble("big.bin")->sub->text());
        shot(k, "group");
        // to one friend
        QString b = peer("Bob");
        c.show(b), QFile::copy(from + "/clear.png", d + "/so para voce.png");
        c.windows[b]->offer({d + "/so para voce.png"});
        // a screenshot, in the group and to one friend
        QImage print(1600, 900, QImage::Format_ARGB32);
        for (int y = 0; y < 900; y++) for (int x = 0; x < 1600; x++) print.setPixelColor(x, y, QColor(x / 7, y / 4, 90));
        QMimeData shot_;
        shot_.setImageData(print);
        DO("a picture can be pasted", k->pen->canInsertFromMimeData(&shot_));
        QMimeData cells;
        cells.setImageData(print), cells.setText("12\t30\n7\t8");
        k->pen->insertFromMimeData(&cells);
        DO("the cells of a table are text", k->basket->all.empty() && k->pen->toPlainText().startsWith("12")); k->pen->clear();
        QMimeData page;
        page.setImageData(print), page.setText("https://example.com/a/cat.png");
        k->pen->insertFromMimeData(&page), QTest::keyClick(k->pen, Qt::Key_Backspace);
        DO("a picture of a page is a picture, and Backspace takes it out", k->basket->all.empty() && k->pen->toPlainText().isEmpty() && !k->go->isEnabled());
        k->pen->insertFromMimeData(&shot_), k->pen->setPlainText("olha isso"), shot(k, "print"), QTest::keyClick(k->pen, Qt::Key_Return);
        auto pasted = [&](const QList<ItemP> &l) { ItemP r; for (const ItemP &i : l) if (i->mine && i->file.startsWith("Picture ") && i->file.endsWith(".png")) r = i; return r; };
        DO("a screenshot goes with the text", until([&] { ItemP i = pasted(c.groups[id]); return i && i->got == 2; }, 15000) && k->basket->all.empty() && QImage(pasted(c.groups[id])->path) == print, pasted(c.groups[id]) ? pasted(c.groups[id])->file : QString("nothing"));
        c.windows[b]->pen->insertFromMimeData(&shot_);
        DO("it waits in the chat of one friend too", c.windows[b]->basket->all.size() == 1 && c.windows[b]->go->isEnabled()); c.windows[b]->go->click();
        DO("and arrives", until([&] { ItemP i = pasted(c.all[b]); return i && i->state == "done"; }, 15000));
        // what no chat shows any more leaves the disk
        make(Chats::pasted() + "/old.png", 1000);
        QStringList mine_{pasted(c.groups[id])->path, pasted(c.all[b])->path};
        const QStringList older{mine_[0], mine_[1], Chats::pasted() + "/old.png"};
        for (const QString &p : older) { QFile f(p); if (f.open(QIODevice::ReadWrite)) f.setFileTime(QDateTime::currentDateTime().addSecs(-600), QFileDevice::FileModificationTime); }
        c.sweep();
        DO("only pasted pictures that a chat shows stay on the disk", !QFileInfo::exists(Chats::pasted() + "/old.png") && QFileInfo::exists(mine_[0]) && QFileInfo::exists(mine_[1]) && QFileInfo(mine_[0]).path() == Chats::pasted(), mine_[0]);
        auto one = [&] { return c.all[b].isEmpty() ? nullptr : dynamic_cast<FileBubble *>(c.windows[b]->shown.value(c.all[b].last()->key)); };
        DO("a picture for one friend", until([&] { return one() && one()->i->state == "done" && one()->view && one()->i->media->known; }, 10000));
        k->offer({d + "/late.bin"}), until([&] { return is("late.bin", "sent"); });
        bubble("doc.bin")->no->click();
        DO("taken back", until([&] { return is("doc.bin", "gone"); }) && bubble("doc.bin")->no->isHidden(), bubble("doc.bin")->sub->text());
        say("agora"), until([&] { return said("ok"); }, 15000);
        // the windows close, the offer stays; once both have it Elo ends
        bool gone = false;
        c.bye = [&] { gone = true; };
        k->close(), c.windows[b]->close(), w.close(), QTest::qWait(50), c.no_window();
        for (const char *n : {"filme.mp4", "som.mp3", "big.bin", "voice-0m05s.opus", "voice-0m03s.opus"}) if (auto i = file(n)) i->state = "gone"; // only the late one counts
        DO("the last window closed, the file is still offered", !gone && c.busy());
        w.s->send("gsay " + id + " fechei");
        DO("both have it, and Elo ends", until([&] { return gone; }, 20000) && file("late.bin")->got == 2, QString::number(file("late.bin")->got));
        w.s->send("gsay " + id + " tchau"), QTest::qWait(1500);
        return bad;
    }
    // Bob and Cid
    DO("nothing is fetched by itself", until([&] { return is("filme.mp4", "wait") && is("foto.jpg", "wait"); }, 20000) && !QFileInfo::exists(d + "/got/filme.mp4") && !shows("filme.mp4"), bubble("filme.mp4")->sub->text());
    DO("and it says whose it is", bubble("filme.mp4")->head && bubble("filme.mp4")->head->text() == "Ana");
    if (bob) shot(k, "before");
    if (bob) QTest::mouseClick(bubble("filme.mp4")->yes, Qt::LeftButton);
    else QTest::mouseClick(bubble("filme.mp4")->no, Qt::LeftButton);
    bubble("foto.jpg")->yes->click();
    DO("the photo comes and is seen", until([&] { return is("foto.jpg", "done") && shows("foto.jpg"); }, 20000) && sum(d + "/got/foto.jpg") == sum(from + "/photo.jpg"));
    auto pasted = [&]() -> FileBubble * { for (const ItemP &i : c.groups[id]) if (i->file.startsWith("Picture ")) return dynamic_cast<FileBubble *>(k->shown.value(i->key)); return nullptr; };
    auto screenshot = [&] { // Ana pastes it when the large one is there
        until([&] { return pasted() && (!bob || pasted()->i->state == "wait"); }, 40000);
        if (bob && pasted()) pasted()->yes->click();
        DO("a pasted screenshot comes and is seen", until([&] { return pasted() && pasted()->i->state == "done" && pasted()->view && pasted()->i->media->known; }, 10000) && QImage(pasted()->i->place()).size() == QSize(1600, 900), pasted() ? pasted()->i->file + " " + pasted()->i->state : QString("none"));
    };
    until([&] { return file("som.mp3") && file("doc.bin") && file("big.bin"); });
    if (!bob) {
        DO("the video that was not wanted stays away", is("filme.mp4", "refused") && !shows("filme.mp4") && bubble("filme.mp4")->yes->isHidden() && !QFileInfo::exists(d + "/got/filme.mp4"), bubble("filme.mp4")->sub->text());
        Settings set(w.s, w.u, &w);
        set.downloads->click();
        screenshot();
        DO("only new group files download automatically", is("som.mp3", "wait") && is("big.bin", "wait") && !QFileInfo::exists(d + "/got/big.bin"));
    } else {
        DO("the video comes and is seen", until([&] { return is("filme.mp4", "done") && shows("filme.mp4"); }, 20000) && sum(d + "/got/filme.mp4") == sum(from + "/h264.mp4"), bubble("filme.mp4")->sub->text());
        auto *v = bubble("filme.mp4")->view.data();
        QTest::mouseClick(v, Qt::LeftButton);
        DO("a click plays it", until([&] { return v->reel && v->reel->now() > 500000; }, 5000));
        bubble("som.mp3")->yes->click();
        DO("a song has a player", until([&] { return shows("som.mp3"); }, 10000) && bubble("som.mp3")->view->is_sound() && bubble("som.mp3")->view->bar->isVisible());
        until([&] { return bubble("voice-0m05s.opus") && bubble("voice-0m03s.opus"); });
        DO("a voice message of 0.23.0 is a file that asks", is("voice-0m05s.opus", "wait") && bubble("voice-0m05s.opus")->yes->isVisible());
        bubble("voice-0m05s.opus")->yes->click(), bubble("voice-0m03s.opus")->yes->click();
        DO("and has a player", until([&] { return shows("voice-0m05s.opus"); }, 10000) && bubble("voice-0m05s.opus")->view->is_sound());
        DO("a damaged sound stays a file, and the window goes on", until([&] { return is("voice-0m03s.opus", "done") && file("voice-0m03s.opus")->media && file("voice-0m03s.opus")->media->bad; }, 10000) && (QTest::qWait(200), !shows("voice-0m03s.opus")));
        bubble("big.bin")->yes->click();
        bool half = until([&] { return is("big.bin", "going") && file("big.bin")->job && file("big.bin")->job->done > 4 << 20; }, 20000);
        bubble("big.bin")->no->click();
        DO("a large one is stopped", half && until([&] { return is("big.bin", "cancelled") && file("big.bin")->job->end != Job::Running; }) && bubble("big.bin")->yes->isVisible() && !QFileInfo::exists(d + "/got/big.bin"), bubble("big.bin")->sub->text() + " " + bubble("big.bin")->yes->text());
        bubble("big.bin")->yes->click();
        DO("and fetched again", until([&] { return is("big.bin", "done"); }, 30000) && QFileInfo(d + "/got/big.bin").size() == 80 << 20 && !shows("big.bin"), bubble("big.bin")->sub->text());
        screenshot();
        shot(k, "after");
        QSize large = bubble("filme.mp4")->size();
        Settings set(w.s, w.u, &w);
        set.embeds->click();
        DO("switched off: only the file", !show_media() && !shows("filme.mp4") && !shows("foto.jpg") && bubble("filme.mp4")->yes->isVisible() && bubble("filme.mp4")->height() < large.height() / 2, bubble("filme.mp4")->yes->text());
        shot(k, "off");
        set.embeds->click();
        DO("and on again", until([&] { return shows("filme.mp4") && bubble("filme.mp4")->size() == large; }));
        k->close(), QTest::qWait(100), c.show(id), k = static_cast<GroupWindow *>(c.rooms.value(id));
        DO("the window closes and opens again with all of it", until([&] { return shows("filme.mp4") && shows("foto.jpg") && shows("som.mp3"); }));
        QString a = peer("Ana");
        until([&] { return c.all[a].size() == 2; }, 20000), c.show(a);
        auto *p = dynamic_cast<FileBubble *>(c.windows[a]->shown.value(c.all[a].first()->key)), *q = dynamic_cast<FileBubble *>(c.windows[a]->shown.value(c.all[a].last()->key));
        p->yes->click(), q->yes->click();
        DO("the picture for one friend is seen", until([&] { return p->view && p->i->media->known; }, 10000) && p->i->state == "done" && p->i->place() == d + "/got/so para voce.png", p->i->place());
        DO("and the pasted one too", until([&] { return q->view && q->i->media->known; }, 10000) && q->i->state == "done" && q->i->file.startsWith("Picture "), q->i->file);
        shot(c.windows[a], "one");
    }
    until([&] { return said("agora"); }, 40000);
    DO("what was taken back cannot be fetched", until([&] { return is("doc.bin", "gone"); }) && bubble("doc.bin")->yes->isHidden(), bubble("doc.bin")->sub->text());
    if (bob) say("ok");
    until([&] { return said("fechei"); }, 20000);
    if (bob) bubble("late.bin")->yes->click();
    DO(bob ? "fetched from who closed the windows" : "another file downloaded automatically", until([&] { return is("late.bin", "done"); }, 15000) && QFileInfo(d + "/got/late.bin").size() == 3 << 20);
    until([&] { return said("tchau"); }, 15000);
    return bad;
}
