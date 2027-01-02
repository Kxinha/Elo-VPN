/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

// The window of a whole network: its chat, its call and the screens that are
// shown to it. The service knows who is there (see group.h).
// Included by chat_ui.h.

// Who is in the call, with a green ring around who speaks.
class Faces_ : public QWidget {
public:
    Service *s;
    VoiceCall *voice;
    QString net;
    QStringList who; // the first one is me, when I am in it
    bool away = false; // one screen has all the place
    QSet<QString> loud;
    QTimer look_;
    static constexpr int Side = 38, Step = 58;
    Faces_(Service *sv, VoiceCall *v, const QString &id) : s(sv), voice(v), net(id)
    {
        connect(&look_, &QTimer::timeout, this, [this] {
            QSet<QString> now;
            for (const QString &w : who) if (w == "me" ? voice->speaking() : voice->speaking(w)) now << w;
            if (now != loud) loud = now, update();
        });
        connect(s, &Service::photoReady, this, [this] { update(); });
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed), hide();
    }
    int across() const { return qMax(1, width() / Step); }
    int rows() const { return (int(who.size()) + across() - 1) / across(); }
    void fill()
    {
        QJsonObject g = net_of(s, net)["group"].toObject();
        QStringList now;
        if (g["in"].toBool()) now << "me";
        for (const auto &x : g["who"].toArray()) now << x.toString();
        QStringList names;
        for (const QString &w : now) names << called(w == "me" ? s->now : friend_of(s, w));
        who = now, setToolTip(names.join("\n")), setAccessibleName(T("In the call: ", "Na chamada: ") + names.join(", "));
        setVisible(!who.isEmpty() && !away), setFixedHeight(qMax(1, rows()) * (Side + 26));
        bool mine = g["in"].toBool();
        if (mine != look_.isActive()) mine ? look_.start(120) : look_.stop();
        if (!mine) loud.clear();
        update();
    }
    void resizeEvent(QResizeEvent *) override { if (!who.isEmpty()) setFixedHeight(rows() * (Side + 26)); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        QFont small = sized(font(), .8), bold = sized(font(), 1, true);
        int n = int(who.size()), a = across();
        for (int i = 0; i < n; i++) {
            int row = i / a, here = qMin(a, n - row * a);
            double x = (width() - here * Step) / 2. + (i % a) * Step, y = row * (Side + 26) + 3;
            QJsonObject p = who[i] == "me" ? s->now : friend_of(s, who[i]);
            QRectF r(x + (Step - Side) / 2., y, Side, Side);
            draw_photo(g, r, s->photo(p), called(p), bold);
            if (loud.contains(who[i])) g.setBrush(Qt::NoBrush), g.setPen(QPen(look::online, 2.2)), g.drawEllipse(r.adjusted(-1.5, -1.5, 1.5, 1.5));
            g.setFont(small), g.setPen(look::soft);
            QString t = who[i] == "me" ? T("You", "Você") : called(p);
            g.drawText(QRectF(x + 2, y + Side + 3, Step - 4, 18), Qt::AlignHCenter | Qt::AlignTop | Qt::TextSingleLine, QFontMetrics(small).elidedText(t, Qt::ElideRight, Step - 4));
        }
    }
};

class GroupWindow : public Room {
public:
    Glyph *phone = new Glyph(Glyph::Phone, {}), *screen_ = new Glyph(Glyph::Screen, {});
    QLabel *title = label("", look::text, 1.12, true), *sub = label("", look::soft, .92), *none = label("", look::faint, .95);
    Faces_ *there;
    CallBar *bar;
    QFrame *ring = new QFrame, *live = new QFrame, *shown_ = new QFrame;
    QLabel *ring_text = label("", look::text, .96, true), *live_text = label("", look::text, .96, true), *shown_text = label("", look::text, .96, true);
    QPushButton *yes = button(T("Join", "Entrar"), true, true), *no = button(T("Decline", "Recusar"), false, true), *tune = MyScreen::tune_button(), *halt = MyScreen::halt_button(), *see = button(T("Watch", "Assistir"), true, true);
    QTimer clock;
    Glyph *face = new Glyph(Glyph::Face, "Emoji"), *clip = new Glyph(Glyph::Clip, T("Send a file", "Mandar um arquivo")), *go = new Glyph(Glyph::Send, T("Send", "Enviar"));
    Faces *faces = nullptr;
    bool opened = false;     // the person wants to see the screens
    GroupWindow(Service *sv, Chats *cs, const QString &net) : Room(sv, cs, net), there(new Faces_(sv, cs->voice, net))
    {
        setMinimumSize(300, 360), resize(420, fits(this, 600));
        auto *h = new QVBoxLayout;
        head->setContentsMargins(20, 0, 18, 0), head->setSpacing(6), head->addLayout(h, 1), head->addWidget(phone), head->addWidget(screen_), head->addWidget(words), head->addWidget(shut);
        h->setSpacing(1), h->addWidget(title), h->addWidget(sub);
        for (QLabel *l : {title, sub}) l->setWordWrap(false), l->setTextFormat(Qt::PlainText), l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        phone->setFocusPolicy(Qt::TabFocus), screen_->setFocusPolicy(Qt::TabFocus);
        connect(phone, &QAbstractButton::clicked, this, [this] { c->voice->join(id); });
        connect(screen_, &QAbstractButton::clicked, this, [this] { c->mine ? c->ask_change(this) : c->ask_share(id, this); });
        under->addWidget(there);
        bar = new CallBar(c->voice, id);
        for (auto *b : bar->findChildren<QPushButton *>()) b->setFocusPolicy(Qt::TabFocus);
        under->addWidget(bar);
        auto strip = [&](QFrame *f, QLabel *t, QList<QPushButton *> bs) {
            auto *r = new QHBoxLayout(f), *o = new QHBoxLayout;
            f->setObjectName("call"), f->setStyleSheet("QFrame#call { background: #212327; border-radius: 10px; }"), f->hide();
            t->setWordWrap(false), t->setTextFormat(Qt::PlainText), t->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            r->setContentsMargins(11, 6, 9, 6), r->addWidget(t, 1);
            for (auto *b : bs) r->addWidget(b), b->setFocusPolicy(Qt::TabFocus);
            o->setContentsMargins(12, 0, 12, 0), o->addWidget(f), column->addLayout(o);
        };
        strip(ring, ring_text, {yes, no}), strip(live, live_text, {tune, halt}), strip(shown_, shown_text, {see});
        no->setStyleSheet(halt->styleSheet());
        connect(yes, &QPushButton::clicked, this, [this] { pen->setFocus(), c->voice->join(id); });
        connect(no, &QPushButton::clicked, this, [this] { pen->setFocus(), s->send("gdecline " + id); });
        connect(tune, &QPushButton::clicked, this, [this] { c->ask_change(this); });
        connect(halt, &QPushButton::clicked, this, [this] { pen->setFocus(), c->unshare(); });
        connect(see, &QPushButton::clicked, this, [this] { // one starts at once; of several the person picks
            const QJsonArray l = screens();
            pen->setFocus(), opened = true, sync();
            if (l.size() == 1) if (auto *o = dynamic_cast<Offered *>(stage->tile(l[0].toObject()["key"].toString()))) o->yes->click();
        });
        connect(&clock, &QTimer::timeout, this, &GroupWindow::fill_live), clock.setInterval(1000);
        connect(c->voice, &VoiceCall::changed, this, &GroupWindow::fill);
        connect(c->voice, &VoiceCall::notice, this, [this](const QString &p, const QString &text) { if (id == p) toast->say(text); });
        none->setAlignment(Qt::AlignCenter), lines->addWidget(none), lines->addStretch(), column->addWidget(area, 1);
        auto *b = new QHBoxLayout;
        b->setContentsMargins(10, 0, 10, 0), b->setSpacing(4);
        b->addWidget(face, 0, Qt::AlignBottom), b->addWidget(clip, 0, Qt::AlignBottom), b->addWidget(pen, 1), b->addWidget(go, 0, Qt::AlignBottom), column->addWidget(waits), column->addLayout(b);
        for (Glyph *g : {face, clip, go}) g->setFixedSize(34, 38), g->setFocusPolicy(Qt::TabFocus);
        toast = new Toast(this);
        pen->enter = [this] { send(); };
        connect(clip, &QAbstractButton::clicked, this, &Room::browse);
        connect(go, &QAbstractButton::clicked, this, [this] { send(); });
        connect(pen, &QPlainTextEdit::textChanged, this, [this] { go->setEnabled(ready()); });
        basket->news = [this] { waits->setVisible(!basket->all.empty()), go->setEnabled(ready()); };
        connect(face, &QAbstractButton::clicked, this, [this] {
            if (!faces) faces = new Faces(this), faces->pick = [this](const QString &e) { pen->insertPlainText(e); };
            faces->move(side->mapToGlobal(QPoint(10, pen->y() - faces->height() - 6))), faces->show();
        });
        connect(s, &Service::changed, this, &GroupWindow::fill);
        for (const ItemP &i : c->groups.value(id)) put(i);
        fill(), pen->setFocus();
    }
    ~GroupWindow() override { c->rooms.remove(id), QTimer::singleShot(0, c, [k = c] { k->look_again(); }); }
    QJsonArray screens() const { return net_of(s, id)["group"].toObject()["screens"].toArray(); }
    bool sharing() const { return c->mine && c->mine->peer == id && !c->mine->key.isEmpty(); }
    // every screen that is shown now: watched, or with a button to watch it; and mine
    void sync() override
    {
        const QJsonArray l = screens();
        int seen = stage->count<ScreenView>();
        if (!seen && (l.isEmpty() || (l.size() == 1 && had && !asking()))) opened = false; // the last one was closed
        had = seen;
        QStringList keys;
        if (opened) for (const auto &x : l) {
            QString key = x.toObject()["key"].toString(), peer = x.toObject()["peer"].toString();
            keys << key;
            if (stage->tile(key)) continue;
            Offered *o = new Offered(s, key, peer, [this, peer, key] {
                pen->setFocus(), c->watch_group(id, peer, key, [w = QPointer<GroupWindow>(this), key](const QString &e) {
                    if (!w) return;
                    w->toast->say(e, true);
                    if (auto *t = dynamic_cast<Offered *>(w->stage->tile(key))) t->waiting(false);
                });
            });
            stage->put(o, int(keys.size()) - 1);
        }
        for (Tile *t : QList<Tile *>(stage->tiles)) if (dynamic_cast<Offered *>(t) && !keys.contains(t->key)) stage->drop(t);
        auto *m = stage->first<MyScreen>();
        if (m && (!opened || !sharing() || m->j != c->mine->job)) stage->drop(m), m = nullptr;
        if (opened && sharing() && !m) {
            m = new MyScreen(s, c->mine->job, [this] { c->ask_change(this); }, [this] { c->unshare(), pen->setFocus(); });
            m->how = [this] { return watchers(); };
            stage->put(m);
        }
        open(opened);
        live->setVisible(sharing() && !opened), shown_->setVisible(!l.isEmpty() && !opened);
    }
    void close_screens() override
    {
        opened = false;
        while (auto *v = stage->first<ScreenView>()) stage->tiles.removeAll(v), v->hide(), v->close();
        sync();
    }
    int had = 0;
    bool asking() const { for (Tile *t : stage->tiles) if (auto *o = dynamic_cast<Offered *>(t)) if (!o->yes->isEnabled()) return true; return false; }
    QString watchers() const
    {
        int n = c->mine && c->mine->crowd ? c->mine->crowd->watching.load() : 0;
        return !n ? T("nobody watches yet", "ninguém assiste ainda") : n == 1 ? T("1 watching", "1 assistindo") : T("%1 watching", "%1 assistindo").arg(n);
    }
    void put(const ItemP &i)
    {
        if (Bubble *b = shown.value(i->key)) return b->fill(), b->fit(most());
        Bubble *b = i->note ? static_cast<Bubble *>(new NoteBubble(i)) : i->file.isEmpty() ? static_cast<Bubble *>(new TextBubble(i)) : file_bubble(i);
        if (i->mine) down = true;
        else if (!i->note) said();
        shown[i->key] = b, none->hide();
        lines->addWidget(b, 0, i->note ? Qt::AlignHCenter : i->mine ? Qt::AlignRight : Qt::AlignLeft), b->fit(most());
        while (shown.size() > 500) {
            auto *o = dynamic_cast<Bubble *>(lines->itemAt(3)->widget());
            if (!o || o->i->job || !o->i->sends.empty()) break;
            shown.remove(o->i->key), lines->removeWidget(o), o->deleteLater();
        }
    }
    void bare(bool on) override { if (there->away != on) there->away = on, there->fill(); }
    void send()
    {
        QString t = pen->toPlainText().replace('\t', "    ").remove('\r').trimmed();
        if (!ready()) return;
        down = true, pen->clear();
        for (const QString &p : ChatWindow::pieces(t)) s->send("gsay " + id + " " + QString(p).replace('\\', "\\\\").replace('\n', "\\n"), [w = QPointer<GroupWindow>(this), p](const QString &e) {
            if (!w || e.isEmpty()) return;
            w->toast->say(problem(e), true);
            if (w->pen->toPlainText().isEmpty()) w->pen->setPlainText(p);
        });
        post();
    }
    void fill() override
    {
        QJsonObject n = net_of(s, id), g = n["group"].toObject();
        bool here = n["state"] == "member" && s->now["on"].toBool(), in = g["in"].toBool();
        int others = int(g["who"].toArray().size()), can = here ? g["can"].toInt() : 0;
        QString nm = n.isEmpty() ? title->property("full").toString() : n["name"].toString();
        title->setProperty("full", nm), title->setText(title->fontMetrics().elidedText(nm, Qt::ElideRight, qMax(80, width() - 120 - (stage->isHidden() ? 0 : 72)))), setWindowTitle(nm);
        QString t = !here ? T("You are disconnected", "Você está desconectado") : !can ? T("Nobody else is here now", "Ninguém mais está aqui agora") : can == 1 ? T("1 friend here", "1 amigo aqui") : T("%1 friends here", "%1 amigos aqui").arg(can);
        const QJsonArray l = screens();
        int n_screens = int(l.size()) + sharing();
        if (others + in) t += "  ·  " + T("%1 in the call", "%1 na chamada").arg(others + in);
        if (n_screens) t += "  ·  " + (n_screens == 1 ? T("1 screen", "1 tela") : T("%1 screens", "%1 telas").arg(n_screens));
        sub->setText(t);
        phone->setVisible(!in), phone->setEnabled(can && !c->voice->busy());
        phone->setToolTip(c->voice->busy() ? problem("busy") : others ? T("Join the call", "Entrar na chamada") : T("Call the group", "Ligar para o grupo")), phone->setAccessibleName(phone->toolTip());
        there->fill();
        bool rings = g["ring"].toBool() && !in;
        ring_text->setText(T("The group is calling", "O grupo está ligando")), ring->setVisible(rings || (others && !in));
        if (!rings) ring_text->setText(T("There is a call", "Tem uma chamada"));
        no->setVisible(rings), yes->setEnabled(!c->voice->busy());
        QStringList names;
        for (const auto &x : l) names << called(friend_of(s, x.toObject()["peer"].toString()));
        shown_text->setText(l.size() == 1 ? T("%1 shows the screen", "%1 mostra a tela").arg(names[0]) : T("%1 screens live", "%1 telas ao vivo").arg(l.size()) + "  ·  " + names.join(", "));
        shown_text->setToolTip(names.join("\n")), see->setText(l.size() == 1 ? T("Watch", "Assistir") : T("View", "Ver"));
        bool mine = c->mine && c->mine->peer == id;
        screen_->setEnabled(mine ? sharing() : can && !c->mine);
        screen_->setToolTip(mine ? T("Change what you share", "Trocar o que você mostra") : c->mine ? T("Already sharing the screen", "A tela já está sendo compartilhada") : T("Share screen", "Compartilhar tela")), screen_->setAccessibleName(screen_->toolTip());
        fill_live();
        if (mine != clock.isActive()) mine ? clock.start() : clock.stop();
        none->setText(T("Only who is in this network can read this.\nIt is gone when Elo closes.", "Só quem está nesta rede lê isto.\nSome quando o Elo fecha."));
        pen->setPlaceholderText(can ? T("Message to the group", "Mensagem para o grupo") : T("Nobody else is here now", "Ninguém mais está aqui agora"));
        if (pen->isEnabled() != !!can) {
            pen->setEnabled(can);
            if (can && isActiveWindow()) pen->setFocus();
        }
        for (Bubble *b : shown) if (auto *f = dynamic_cast<FileBubble *>(b)) if (!f->i->mine && !f->yes->isHidden() && f->i->state != "done" && f->yes->isEnabled() != f->there()) f->fill(); // who offers it came or went
        face->setEnabled(can), clip->setEnabled(can), go->setEnabled(ready());
        sync();
    }
    void fill_live()
    {
        if (!c->mine || c->mine->peer != id) return;
        const auto &j = *c->mine->job;
        int n = c->mine->crowd ? c->mine->crowd->watching.load() : 0;
        live_text->setText((c->mine->window ? T("Your window", "Sua janela") : T("Your screen", "Sua tela")) + "  ·  " + watchers());
        live->setToolTip(!n || !j.w ? QString() : QString("%1 × %2  ·  %3 fps  ·  %4 Mbit/s").arg(j.w.load()).arg(j.h.load()).arg(j.rate.load()).arg(j.kbit * n / 1000., 0, 'f', 1));
    }
};

inline void Chats::show_group(const QString &net)
{
    QWidget *&w = rooms[net];
    if (!w) w = new GroupWindow(s, this, net), w->show();
    else if (!w->isActiveWindow()) return to_front(w);
    w->raise(), w->activateWindow();
}
inline void Chats::group_said(const QJsonObject &o)
{
    QString net = o["net"].toString(), key = o["peer"].toString() + o["key"].toString();
    QList<ItemP> &l = groups[net];
    ItemP i;
    for (const ItemP &x : l) if (x->key == key) i = x;
    if (!i) {
        l << (i = std::make_shared<Item>());
        i->key = key, i->net = net, i->mine = o["mine"].toBool(), i->text = o["text"].toString(), i->at = qint64(o["at"].toDouble());
        i->file = o["file"].toString(), i->size = qint64(qBound(0., o["size"].toDouble(), 9e15));
        if (!i->mine) i->who = o["name"].toString();
        if (l.size() > 500) l.removeFirst();
    }
    bool fresh = i->state.isEmpty();
    i->state = o["state"].toString(), i->reach = o["reach"].toInt();
    placed(i, o, o["key"].toString(), "gpath " + net + " " + i->from() + " " + o["key"].toString());
    if (i->job && i->state != "going" && i->state != "done") i->job->stop = true;
    if (i->state == "gone") for (const auto &j : i->sends) j->stop = true;
    group_put(i);
    if (fresh) auto_download(net, i);
    leave();
}
inline void Chats::group_put(const ItemP &i) { if (auto *w = static_cast<GroupWindow *>(rooms.value(i->net))) w->put(i); }
// a friend accepted a file of mine: a copy goes to the window of that friend
inline void Chats::group_wanted(const QString &peer, const QString &net, const QString &key, quint16 port, const QByteArray &token)
{
    for (const ItemP &i : groups.value(net)) if (i->mine && i->key.mid(8) == key) {
        if (!i->offered() || !paths.contains(key) || token.size() != 16) return;
        auto job = std::make_shared<Job>();
        quint32 to = inet_addr(friend_of(s, peer)["ip"].toString().toLatin1().constData());
        job->path = paths.value(key), job->size = i->size, job->token = token;
        if (i->sends.empty()) i->clock.start(), i->last = 0, i->speed = 0;
        i->sends.push_back(job);
        std::thread([job, to, port] { job->end = send_file(*job, to, port); }).detach();
        return beat.start(), group_put(i);
    }
}
inline void Chats::group_complain(const QString &net, const QString &e) { static_cast<GroupWindow *>(rooms.value(net))->toast->say(e, true); }
// who came into the call that I am in, as a line in the chat
inline void Chats::group_joined(const QString &net, const QString &peer)
{
    static int count;
    QList<ItemP> &l = groups[net];
    l << std::make_shared<Item>();
    ItemP i = l.last();
    i->key = "joined" + QString::number(++count), i->note = true, i->who = called(friend_of(s, peer)), i->at = QDateTime::currentMSecsSinceEpoch(), i->state = "sent";
    i->text = T("%1 joined the call", "%1 entrou na chamada").arg(i->who);
    if (l.size() > 500) l.removeFirst();
    if (auto *w = static_cast<GroupWindow *>(rooms.value(net))) w->put(i);
}
// a screen that I watch ends when it is not shown any more
inline void Chats::group_state()
{
    bool news = false;
    for (size_t k = seeing.size(); k-- > 0;) {
        auto w = seeing[k];
        bool on = false;
        for (const auto &x : net_of(s, w->net)["group"].toObject()["screens"].toArray()) on |= x.toObject()["key"] == w->key;
        if (on && !w->job->end && (w->view || !w->opened)) continue;
        seeing.erase(seeing.begin() + qsizetype(k)), news = true;
        w->job->stop = true;
        if (w->view) static_cast<ScreenView *>(w->view.data())->over();
    }
    if (news) for (QWidget *w : rooms) static_cast<GroupWindow *>(w)->fill();
}
inline void Chats::group_watcher(const QString &peer, quint16 port, const QByteArray &token)
{
    if (!mine || !mine->crowd || token.size() != 16) return;
    std::lock_guard<std::mutex> g(mine->crowd->lock);
    mine->crowd->asks.push_back({inet_addr(friend_of(s, peer)["ip"].toString().toLatin1().constData()), port, token});
}
inline void Chats::watch_group(const QString &net, const QString &peer, const QString &key, std::function<void(QString)> bad)
{
    QJsonObject o;
    for (const auto &x : net_of(s, net)["group"].toObject()["screens"].toArray()) if (x.toObject()["key"] == key && x.toObject()["peer"] == peer) o = x.toObject();
    if (o.isEmpty()) return bad(problem("gone"));
    if (sees(key)) return;
    if (seeing.size() >= ScreensMost) return bad(T("You are already watching 8 screens", "Você já está assistindo a 8 telas"));
    sockaddr_in a{};
    size_of_address n = sizeof a;
    a.sin_family = AF_INET, a.sin_addr.s_addr = inet_addr(s->now["ip"].toString().toLatin1().constData());
    int door = new_socket(true);
    if (::bind(door, reinterpret_cast<sockaddr *>(&a), sizeof a) || ::listen(door, 4) || ::getsockname(door, reinterpret_cast<sockaddr *>(&a), &n)) return hang_up(door), bad(T("Could not open a port for your friend", "Não deu para abrir uma porta para o seu amigo"));
    QByteArray t(16, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(t.data()), reinterpret_cast<quint32 *>(t.data() + 16));
    auto one = std::make_shared<Watching>();
    one->net = net, one->key = key, one->job = std::make_shared<ScreenJob>(), one->job->token = t;
    seeing.push_back(one);
    quint32 from = inet_addr(friend_of(s, peer)["ip"].toString().toLatin1().constData());
    bool sound = o["what"].toInt() & 2;
    s->send(QString("gtake %1 %2 %3 %4 ").arg(net, peer, key).arg(ntohs(a.sin_port)) + t.toHex(), [this, one, door, from, sound, peer, bad](const QString &e) {
        auto at = std::find(seeing.begin(), seeing.end(), one);
        auto *w = static_cast<GroupWindow *>(rooms.value(one->net));
        if (!e.isEmpty() || at == seeing.end() || !w) { // refused, over, or the window was closed meanwhile
            hang_up(door), one->job->stop = true;
            if (at != seeing.end()) seeing.erase(at);
            return bad(problem(e.isEmpty() ? QString("gone") : e));
        }
        auto job = one->job;
        std::thread([job, door, from] { job->end = watch_screen(job, door, from); }).detach();
        if (sound) job->sound.play(file().value("voice/output").toByteArray().toStdString());
        auto *v = new ScreenView(s, one->key, peer, job, sound);
        one->view = v, one->opened = true;
        v->bye = [this] { QTimer::singleShot(0, this, [this] { group_state(), leave(); }); };
        auto *look = new QTimer(v); // it ended without the service knowing: the connection fell
        connect(look, &QTimer::timeout, this, &Chats::group_state), look->start(500);
        w->seat(v), w->fill();
    });
}
