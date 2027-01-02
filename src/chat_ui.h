/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

// The chat and the files, the part of the window. The service delivers the
// messages and says what happened (see chat.h). The content of a file goes
// straight from one window to the other over TCP, inside the tunnel, and only
// after the person on the other side accepted it.
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#ifndef Q_OS_WIN
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#endif

// ---------------------------------------------------------------------- sockets
// give and take wait up to a second, and then say later(), so that whoever
// calls them can see if it should still go on.
#ifdef Q_OS_WIN
static void hang_up(int fd) { ::closesocket(SOCKET(fd)); }
static bool later() { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINTR; }
static bool ready(int fd, bool out, int ms) // SO_RCVTIMEO can lose data there
{
    WSAPOLLFD p{SOCKET(fd), SHORT(out ? POLLOUT : POLLIN), 0};
    if (WSAPoll(&p, 1, ms) > 0) return true;
    return WSASetLastError(WSAEWOULDBLOCK), false;
}
static qint64 give(int fd, const char *b, qint64 n) { return ready(fd, true, 1000) ? ::send(SOCKET(fd), b, int(n), 0) : -1; }
static qint64 take(int fd, char *b, qint64 n) { return ready(fd, false, 1000) ? ::recv(SOCKET(fd), b, int(n), 0) : -1; }
static int new_socket(bool = false)
{
    SOCKET s = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    u_long on = 1;
    if (s != INVALID_SOCKET) ::ioctlsocket(s, FIONBIO, &on);
    return int(s);
}
static bool call(int fd, const sockaddr_in &a)
{
    fd_set yes, no;
    timeval t{3, 0};
    if (!::connect(SOCKET(fd), reinterpret_cast<const sockaddr *>(&a), sizeof a)) return true;
    if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
    yes.fd_count = no.fd_count = 1, yes.fd_array[0] = no.fd_array[0] = SOCKET(fd);
    return ::select(0, nullptr, &yes, &no, &t) > 0 && FD_ISSET(SOCKET(fd), &yes);
}
static int answer(int door, sockaddr_in *who)
{
    int n = sizeof *who, fd = ready(door, false, 200) ? int(::accept(SOCKET(door), reinterpret_cast<sockaddr *>(who), &n)) : -1;
    if (fd >= 0) SetHandleInformation(HANDLE(SOCKET(fd)), HANDLE_FLAG_INHERIT, 0);
    return fd;
}
using size_of_address = int;
#else
static void hang_up(int fd) { ::close(fd); }
static bool later() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
static void patient(int fd, int seconds)
{
    timeval t{seconds, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t), setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
}
static qint64 give(int fd, const char *b, qint64 n) { return ::send(fd, b, size_t(n), MSG_NOSIGNAL); }
static qint64 take(int fd, char *b, qint64 n) { return ::recv(fd, b, size_t(n), 0); }
static int new_socket(bool listens = false) { return ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | (listens ? SOCK_NONBLOCK : 0), 0); }
static bool call(int fd, const sockaddr_in &a)
{
    patient(fd, 3);
    bool ok = !::connect(fd, reinterpret_cast<const sockaddr *>(&a), sizeof a);
    return patient(fd, 1), ok;
}
static int answer(int door, sockaddr_in *who)
{
    pollfd p{door, POLLIN, 0};
    socklen_t n = sizeof *who;
    int fd = poll(&p, 1, 200) > 0 ? ::accept4(door, reinterpret_cast<sockaddr *>(who), &n, SOCK_CLOEXEC) : -1;
    if (fd >= 0) patient(fd, 1);
    return fd;
}
using size_of_address = socklen_t;
#endif

static QString bytes_of(double n) { return QLocale().formattedDataSize(qint64(n), 1, QLocale::DataSizeTraditionalFormat); }

// ------------------------------------------------------------ one file on its way
// It runs in a thread of its own; the window only looks at these numbers.
struct Job {
    enum End { Running, Fine, Broken, NoRoom, NoWrite, NoRead, Changed };
    std::atomic<qint64> done{0};
    std::atomic<int> end{Running};
    std::atomic<bool> stop{false};
    QString path;            // where it is, or where it goes; written before end
    bool replace = false;    // the person said yes to it
    qint64 size = 0;
    QByteArray token;
};
static constexpr int Piece = 1 << 20, Patience = 45000;

// All of it, or false: the other side is gone, silent for too long, or it was cancelled.
static bool move_all(int fd, char *b, qint64 n, bool out, const Job &j, int patience = Patience, Job::End *closed = nullptr)
{
    QElapsedTimer quiet;
    for (quiet.start(); n > 0;) {
        qint64 k = out ? give(fd, b, n) : take(fd, b, n);
        if (k < 0 && later() && !j.stop && quiet.elapsed() < patience) continue;
        if (!k && closed) *closed = Job::Fine; // the other side said goodbye
        if (j.stop || k <= 0) return false;
        b += k, n -= k, quiet.restart();
    }
    return true;
}
// "photo.png", "photo (2).png"…
static QString other_name(const QString &path, int n)
{
    QFileInfo f(path);
    QString s = f.fileName().endsWith(".tar." + f.suffix()) ? "tar." + f.suffix() : f.suffix(), b = f.fileName();
    if (!s.isEmpty()) b.chop(s.size() + 1), s.prepend('.');
    return f.path() + "/" + b + QString(" (%1)").arg(n) + s;
}
#ifdef Q_OS_WIN
static QString whole_path(const QString &path) // written so that a long one is not refused
{
    QString s = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    return s.startsWith("\\\\") ? "\\\\?\\UNC" + s.mid(1) : "\\\\?\\" + s;
}
#endif
// What came from another PC says so, as after a download: Windows then checks
// a program before it runs for the first time.
static void from_outside(const QString &path)
{
#ifdef Q_OS_WIN
    static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    QString s = whole_path(path) + ":Zone.Identifier";
    DWORD n;
    HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(s.utf16()), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) WriteFile(h, zone, sizeof zone - 1, &n, nullptr), CloseHandle(h);
#else
    Q_UNUSED(path);
#endif
}
// The window of the friend, and nobody else, comes in: it knows the password.
static int let_in(Job &j, int door, quint32 from)
{
    int fd = -1;
    QElapsedTimer t;
    for (t.start(); fd < 0 && !j.stop && t.elapsed() < 60000;) {
        sockaddr_in a{};
        if ((fd = answer(door, &a)) < 0) continue;
        char said[16];
        if (a.sin_addr.s_addr != from || !move_all(fd, said, sizeof said, false, j) || memcmp(said, j.token.constData(), sizeof said)) hang_up(fd), fd = -1;
    }
    hang_up(door);
    return fd;
}
static int reach(Job &j, quint32 to, quint16 port)
{
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = to, a.sin_port = htons(port);
    int fd = -1;
    for (int n = 0; fd < 0 && n < 20 && !j.stop; n++) {
        fd = new_socket();
        if (call(fd, a)) break;
        hang_up(fd), fd = -1, QThread::msleep(300);
    }
    return fd;
}
static Job::End receive_file(Job &j, int door, quint32 from)
{
    int fd = let_in(j, door, from);
    if (fd < 0) return Job::Broken;
    QFile f(j.path + ".part");
    for (int n = 2; f.exists() && n < 1000; n++) f.setFileName(j.path + QString(".%1.part").arg(n));
    bool made = f.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    Job::End r = made ? Job::Fine : Job::NoWrite;
    std::unique_ptr<char[]> b(new char[Piece]);
    while (r == Job::Fine && j.done < j.size) {
        qint64 n;
        QElapsedTimer quiet;
        for (quiet.start(); (n = take(fd, b.get(), qMin<qint64>(Piece, j.size - j.done))) < 0 && later() && !j.stop && quiet.elapsed() < Patience;) {}
        if (n <= 0 || j.stop) r = Job::Broken;
        else if (f.write(b.get(), n) != n) r = Job::NoRoom;
        else j.done += n;
    }
    if (r == Job::Fine && !f.flush()) r = Job::NoRoom;
    f.close();
    if (r == Job::Fine) from_outside(f.fileName());
    if (r == Job::Fine) {
        QString to = j.path;
        if (j.replace) QFile::remove(to);
        for (int n = 2; !QFile::rename(f.fileName(), to); n++) { // never over a file that is there
            if (n > 999 || !QFileInfo::exists(to)) { r = Job::NoWrite; break; }
            to = other_name(j.path, n);
        }
        if (r == Job::Fine) j.path = to;
    }
    if (r != Job::Fine && made) QFile::remove(f.fileName());
    if (r == Job::Fine) { char ok = 'K'; move_all(fd, &ok, 1, true, j); }
    hang_up(fd);
    return r;
}
static Job::End send_file(Job &j, quint32 to, quint16 port)
{
    QFile f(j.path);
    if (!f.open(QIODevice::ReadOnly)) return Job::NoRead;
    if (f.size() != j.size) return Job::Changed;
    int fd = reach(j, to, port);
    if (fd < 0) return Job::Broken;
    Job::End r = move_all(fd, j.token.data(), j.token.size(), true, j) ? Job::Fine : Job::Broken;
    std::unique_ptr<char[]> b(new char[Piece]);
    while (r == Job::Fine && j.done < j.size) {
        qint64 n = f.read(b.get(), qMin<qint64>(Piece, j.size - j.done));
        if (n <= 0) r = n < 0 ? Job::NoRead : Job::Changed;
        else for (qint64 at = 0, k; at < n; at += k, j.done += k) { // in steps, so that a slow line also shows progress
            k = qMin<qint64>(n - at, 65536);
            if (!move_all(fd, b.get() + at, k, true, j)) { r = Job::Broken; break; }
        }
    }
    char ok = 0; // the friend has it all, on the disk
    if (r == Job::Fine && (!move_all(fd, &ok, 1, false, j) || ok != 'K')) r = Job::Broken;
    hang_up(fd);
    return r;
}

#include "screen_ui.h"
#include "media_ui.h"

struct Item {
    QString key, text, file, screen, state, why;
    QString remote;          // the use of a PC: "0", or what this friend may use without a question
    bool wish = false, admin = false; // of that: asked for also as administrator; this PC allows it now
    QString path;            // where the file is on this PC
    QString net;             // of a group: the key then begins with whose it is
    int reach = 0, got = 0;  // a file of mine in a group: who was told of it, and who has it
    std::vector<std::shared_ptr<Job>> sends; // the copies on their way
    std::shared_ptr<Media> media;
    QString who;             // in a group: who wrote it, when it was not me
    bool mine = false, note = false; // note: something that happened, not a message
    qint64 at = 0, size = 0;
    std::shared_ptr<Job> job;
    QElapsedTimer clock;
    qint64 last = 0;
    double speed = 0;
    QElapsedTimer began;     // the screen
    qint64 lasted = -1;      // seconds, once it ended
    bool live() const { return !screen.isEmpty() || !remote.isEmpty(); }
    bool said() const { return file.isEmpty() && !live(); } // a message
    bool open() const { return !said() && (state == "wait" || state == "going"); }
    bool offered() const { return mine && !net.isEmpty() && !file.isEmpty() && (state == "sending" || state == "sent" || state == "part"); }
    QString from() const { return key.left(8); } // in a group
    QString place() const { return !path.isEmpty() ? path : job && state == "done" ? job->path : QString(); }
};
using ItemP = std::shared_ptr<Item>;

// ------------------------------------------------------------- what is on the screen
class Bubble : public QWidget {
public:
    ItemP i;
    explicit Bubble(ItemP x) : i(std::move(x)) { setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed); }
    virtual void fit(int most) = 0; // as wide as its text, up to this
    virtual void fill() = 0;
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.setPen(Qt::NoPen), g.setBrush(i->mine ? QColor(0x36, 0x39, 0x41) : look::card), g.drawRoundedRect(rect(), 12, 12);
    }
    QString when() const { return QLocale().toString(QDateTime::fromMSecsSinceEpoch(i->at).time(), QLocale::ShortFormat); }
};
class TextBubble : public Bubble {
public:
    class View : public QTextEdit { // can be selected, wraps long words, lets the wheel through
    public:
        void wheelEvent(QWheelEvent *e) override { e->ignore(); }
        void contextMenuEvent(QContextMenuEvent *e) override
        {
            QMenu m;
            m.setWindowFlag(Qt::FramelessWindowHint), m.setAttribute(Qt::WA_TranslucentBackground);
            connect(m.addAction(T("Copy", "Copiar")), &QAction::triggered, this, [this] { copy_text(textCursor().hasSelection() ? textCursor().selection().toPlainText() : toPlainText()); });
            m.exec(e->globalPos());
        }
        void focusOutEvent(QFocusEvent *e) override
        {
            QTextEdit::focusOutEvent(e);
            if (e->reason() == Qt::PopupFocusReason) return;
            QTextCursor c = textCursor();
            c.clearSelection(), setTextCursor(c);
        }
    } *v = new View;
    QLabel *foot = label("", look::faint, .78), *head = nullptr;
    explicit TextBubble(ItemP x) : Bubble(std::move(x))
    {
        if (!i->who.isEmpty()) head = label("", look::soft, .85, true), head->setParent(this), head->setWordWrap(false), head->setTextFormat(Qt::PlainText);
        v->setParent(this), foot->setParent(this), foot->setWordWrap(false);
        v->setReadOnly(true), v->setFrameShape(QFrame::NoFrame), v->setFocusPolicy(Qt::ClickFocus), v->setObjectName("said");
        v->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff), v->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        v->document()->setDocumentMargin(0), v->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        if (only_emoji(i->text)) v->setFont(sized(font(), 2.2));
        v->setPlainText(i->text), fill();
    }
    static bool only_emoji(const QString &t)
    {
        const QList<uint> u = t.toUcs4();
        if (u.isEmpty() || u.size() > 12) return false;
        for (uint c : u) if (!(c >= 0x1f000 || (c >= 0x2190 && c < 0x2c00) || c == 0x200d || c == 0xfe0f)) return false;
        return true;
    }
    void fill() override
    {
        bool lost = i->state == "lost";
        foot->setText(when() + (lost ? "  ·  " + T("not delivered", "não entregue") : i->state == "part" ? "  ·  " + T("did not reach everybody", "não chegou a todos") : QString())), tint(foot, lost ? look::trouble : look::faint), foot->adjustSize();
        if (width() < foot->width() + 24) resize(foot->width() + 24, height()), setFixedSize(size());
    }
    void fit(int most) override
    {
        QTextDocument *d = v->document();
        d->setTextWidth(most - 26);
        int w = qMin(most - 26, int(std::ceil(d->idealWidth())) + 1);
        d->setTextWidth(w);
        int h = int(std::ceil(d->size().height())), top = 8, all = qMax(w, foot->width()) + 24;
        if (head) {
            head->setText(head->fontMetrics().elidedText(i->who, Qt::ElideRight, most - 26)), head->adjustSize(), head->move(12, 7);
            all = qMax(all, head->width() + 24), top += head->height() + 1;
        }
        v->setGeometry(12, top, w + 2, h), foot->move(all - 12 - foot->width(), top + h + 1);
        setFixedSize(all, top + h + foot->height() + 7);
    }
};
// "Bob joined the call", in the middle and without a bubble.
class NoteBubble : public Bubble {
    QLabel *t = label("", look::faint, .85);
public:
    explicit NoteBubble(ItemP x) : Bubble(std::move(x)) { t->setParent(this), t->setTextFormat(Qt::PlainText), t->setWordWrap(false), fill(); }
    void paintEvent(QPaintEvent *) override {}
    void fill() override {}
    void fit(int most) override
    {
        QString end = "  ·  " + when();
        t->setText(t->fontMetrics().elidedText(i->text, Qt::ElideRight, most - t->fontMetrics().horizontalAdvance(end)) + end), t->adjustSize(), t->move(0, 4);
        setFixedSize(t->width(), t->height() + 8);
    }
};
class FileBubble : public Bubble {
public:
    QLabel *name = label("", look::text, 1, true), *sub = label("", look::soft, .9), *head = nullptr;
    QProgressBar *bar = new QProgressBar;
    QPushButton *yes = button("", true, true), *no = button("", false, true);
    std::function<void(bool)> press;
    std::function<bool()> there; // in a group: who offers it is online
    QWidget *holder = new QWidget; // the picture or the player
    QPointer<MediaView> view;
    QHBoxLayout *row = new QHBoxLayout, *pair = new QHBoxLayout;
    FileBubble(ItemP x, std::function<void(bool)> f, std::function<bool()> up = {}) : Bubble(std::move(x)), press(std::move(f)), there(std::move(up))
    {
        auto *v = new QVBoxLayout(this), *w = new QVBoxLayout;
        v->setContentsMargins(0, 0, 0, 0), v->setSpacing(0), w->setSpacing(3), row->setSpacing(8);
        if (!i->who.isEmpty()) head = label("", look::soft, .85, true), head->setWordWrap(false), head->setContentsMargins(12, 7, 12, 0), head->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred), v->addWidget(head);
        v->addWidget(holder, 0, Qt::AlignHCenter), holder->hide();
        name->setWordWrap(false), name->setToolTip(i->file), sub->setMinimumHeight(sub->fontMetrics().height());
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        bar->setRange(0, 1000), bar->setTextVisible(false), bar->setFixedHeight(6);
        pair->setContentsMargins(0, 4, 0, 0), pair->setSpacing(6), pair->addWidget(yes), pair->addWidget(no), pair->addStretch();
        w->addWidget(name), w->addWidget(sub), w->addWidget(bar), w->addLayout(pair), row->addLayout(w, 1), v->addLayout(row);
        connect(yes, &QPushButton::clicked, this, [this] { press(true); });
        connect(no, &QPushButton::clicked, this, [this] { press(false); });
        fill();
    }
    ~FileBubble() override { if (view && view->alone) delete view.data(); }
    void paintEvent(QPaintEvent *e) override
    {
        Bubble::paintEvent(e);
        if (view && !holder->isHidden()) return;
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.translate(30, 30 + (head ? head->height() - 3 : 0));
        g.setPen(Qt::NoPen), g.setBrush(i->mine ? QColor(0x4a, 0x4e, 0x58) : look::raised), g.drawEllipse(QPointF(0, 0), 17, 17);
        g.setBrush(Qt::NoBrush), g.setPen(QPen(look::text, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (!i->remote.isEmpty()) return Glyph::far_mouse(g);
        if (!i->screen.isEmpty()) return Glyph::monitor(g);
        g.drawPolygon(QPolygonF{{-5.5, -7.5}, {1.5, -7.5}, {5.5, -3.5}, {5.5, 7.5}, {-5.5, 7.5}}), g.drawPolyline(QPolygonF{{1.5, -7.5}, {1.5, -3.5}, {5.5, -3.5}});
    }
    static QString left_of(double speed, qint64 left)
    {
        QString t = speed > 0 ? "  ·  " + bytes_of(speed) + "/s" : QString();
        if (speed <= 0 || left <= 0) return t;
        qint64 s = qint64(double(left) / speed) + 1;
        return t + "  ·  " + (s < 60 ? QString::number(s) + " s" : s < 3600 ? QString::number((s + 30) / 60) + " min" : QString("%1 h %2 min").arg(s / 3600).arg(s % 3600 / 60));
    }
    void fill() override
    {
        if (i->live()) return fill_screen();
        const QString &st = i->state;
        QString z = bytes_of(double(i->size)), t;
        bool going = st == "going", moves = going && i->job, group = !i->net.isEmpty(), can = st == "wait" && !i->mine;
        if (group && i->mine) {
            qint64 d = 0, all = 0;
            for (const auto &j : i->sends) d += j->done, all += j->size;
            moves = !i->sends.empty();
            t = z + "  ·  " + (st == "sending" ? T("offering…", "oferecendo…") : st == "gone" ? T("cancelled", "cancelado") : st == "lost" ? T("nobody got the offer. It needs Elo 0.15.0 there.", "ninguém recebeu a oferta. Precisa do Elo 0.15.0 lá.")
                : i->got ? T("%1 of %2 have it", "%1 de %2 já têm").arg(i->got).arg(qMax(i->got, i->reach)) : i->reach == 1 ? T("offered to 1 friend", "oferecido a 1 amigo") : T("offered to %1 friends", "oferecido a %1 amigos").arg(i->reach));
            if (moves) t += "\n" + (i->sends.size() == 1 ? T("sending 1 copy", "enviando 1 cópia") : T("sending %1 copies", "enviando %1 cópias").arg(i->sends.size())) + left_of(i->speed, all - d), bar->setValue(all ? int(double(d) / double(all) * 1000) : 0);
        } else if (st == "wait") t = z + "  ·  " + (i->mine ? T("waiting for the yes", "esperando aceitar") : group ? T("for whoever wants it", "para quem quiser") : T("wants to send you", "quer mandar para você"));
        else if (going) {
            qint64 d = i->job ? i->job->done.load() : 0;
            t = T("%1 of %2", "%1 de %2").arg(bytes_of(double(d)), z) + left_of(i->speed, i->size - d);
            bar->setValue(i->size ? int(double(d) / double(i->size) * 1000) : 0);
        } else if (st == "done") t = z + "  ·  " + (i->mine ? T("sent", "enviado") : T("received", "recebido"));
        else t = z + "  ·  " + (st == "refused" ? (i->mine ? T("refused", "recusado") : T("you refused", "você recusou")) : st == "cancelled" ? T("cancelled", "cancelado") : st == "gone" ? T("no longer offered", "não está mais disponível") : T("did not finish", "não terminou"));
        if (!i->why.isEmpty()) t += "\n" + i->why;
        if (group && !i->mine && (st == "cancelled" || st == "failed")) can = true; // it is still there to be fetched again
        bool got = st == "done" && !i->mine && !i->place().isEmpty(), up = !can || !there || there();
        if (can && !up) t += "\n" + T("Offline now", "Offline agora");
        sub->setText(t), tint(sub, st == "failed" || st == "lost" ? look::trouble : look::soft), bar->setVisible(moves);
        yes->setText(got ? T("Open folder", "Abrir pasta") : st == "wait" ? T("Accept", "Aceitar") : T("Try again", "Tentar de novo")), yes->setVisible(got || can), yes->setEnabled(up), yes->setToolTip(got ? i->place() : QString());
        no->setText(can ? T("Refuse", "Recusar") : T("Cancel", "Cancelar")), no->setVisible(st == "wait" || going || (i->offered() && (!i->reach || i->got < i->reach || moves)));
        if (yes->property("main").toBool() == got) yes->setProperty("main", !got), yes->style()->unpolish(yes), yes->style()->polish(yes); // the question stands out, the folder does not
        show_it();
        if (parentWidget()) fit(most_);
    }
    // what the file shows, once it is on this PC
    void show_it()
    {
        QString path = i->place();
        int kind = media_kind(i->file);
        bool want = kind && show_media() && !path.isEmpty() && (i->mine || i->state == "done") && !(i->media && i->media->bad && i->media->path == path);
        if (want && (!i->media || i->media->path != path)) {
            if (view) delete view.data();
            i->media = std::make_shared<Media>(), i->media->path = path, i->media->kind = kind;
        }
        if (want && !view && QFileInfo(path).isFile()) {
            view = new MediaView(i->media), view->setParent(holder), view->hide();
            view->news = [this] { FileBubble *b = this; b->show_it(), b->fit(b->most_); }; // one that cannot be shown goes away there, and this with it
            if (!i->media->known) view->look();
        }
        if (!want && view) delete view.data();
        bool on = view && i->media->known;
        QPushButton *one = on && yes->isHidden() != no->isHidden() ? yes->isHidden() ? no : yes : nullptr; // a single button goes beside the name
        if (on) view->show();
        holder->setVisible(on);
        row->setContentsMargins(on ? 12 : 56, on ? 7 : head ? 5 : 10, one ? 10 : 14, on ? 9 : 10);
        for (QPushButton *b : {no, yes}) if ((b == one) != (row->indexOf(b) >= 0)) b == one ? (pair->removeWidget(b), row->addWidget(b, 0, Qt::AlignVCenter)) : (row->removeWidget(b), pair->insertWidget(b == yes ? 0 : pair->indexOf(yes) + 1, b));
    }
    void fill_screen()
    {
        const QString &st = i->state;
        bool wait = st == "wait", going = st == "going", use = !i->remote.isEmpty(), always = use && i->remote != "0";
        QString t = wait ? (i->mine ? T("waiting for the yes", "esperando aceitar") : !use ? T("wants to show you", "quer mostrar para você") : always ? T("coming in…", "entrando…") : i->wish ? T("wants to use your PC as administrator", "quer usar o seu PC como administrador") : T("wants to use your PC", "quer usar o seu PC")) + (i->screen.contains("sound") ? T(", with sound", ", com som") : QString())
                  : going ? (use ? i->mine ? T("you are using it", "você está usando") : T("using this PC", "usando este PC") : i->mine ? T("live", "ao vivo") : T("watching", "assistindo"))
                  : st == "refused" ? (i->mine ? T("refused", "recusado") : T("you refused", "você recusou"))
                  : st == "lost" ? T("nobody is signed in on that PC", "ninguém está com a sessão aberta nesse PC")
                  : st == "failed" ? T("the connection was lost", "a conexão caiu") : use && i->lasted < 0 ? T("no answer", "sem resposta") : T("ended", "terminou");
        if (!i->why.isEmpty()) t = i->why;
        if (!wait && !going && i->lasted >= 0) t += "  ·  " + minutes(i->lasted);
        sub->setText(t), tint(sub, st == "failed" || st == "lost" ? look::trouble : look::soft), bar->hide();
        yes->setText(use ? T("Accept", "Aceitar") : T("Watch", "Assistir")), yes->setVisible(wait && !i->mine && !always && !i->job);
        no->setText(going ? T("Stop", "Parar") : i->mine ? T("Cancel", "Cancelar") : T("Refuse", "Recusar")), no->setVisible(wait || going);
        row->setContentsMargins(56, 10, 14, 10);
        if (parentWidget()) fit(most_);
    }
    QString named() const { return !i->remote.isEmpty() ? T("Remote access", "Acesso remoto") : i->screen.isEmpty() ? i->file : i->screen.startsWith("window") ? T("Window", "Janela") : T("Screen", "Tela"); }
    int most_ = 300;
    void fit(int most) override
    {
        most_ = most;
        bool on = view && i->media->known;
        int w = qMin(most, 310), side = 0;
        if (on) {
            QSize s = view->shape(most - 10);
            w = qMax(s.width() + 10, qMin(most, 250));
            holder->setFixedSize(w - 10, s.height() + 5);
            view->rest_at(QRect((w - 10 - s.width()) / 2, 5, s.width(), s.height()));
            for (QPushButton *b : {yes, no}) if (row->indexOf(b) >= 0) side = b->sizeHint().width() + row->spacing();
        }
        if (head) head->setText(head->fontMetrics().elidedText(i->who, Qt::ElideRight, w - 26));
        const QMargins m = row->contentsMargins();
        name->setText(name->fontMetrics().elidedText(named(), Qt::ElideMiddle, w - m.left() - m.right() - side - 2));
        row->invalidate(), layout()->invalidate(), layout()->activate();
        setFixedSize(w, layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(w) : layout()->sizeHint().height());
    }
};

// The usual ones, in the font of the system.
class Faces : public QFrame {
public:
    std::function<void(QString)> pick;
    explicit Faces(QWidget *p) : QFrame(p, Qt::Popup | Qt::FramelessWindowHint)
    {
        static const char *const all = "😀 😃 😄 😁 😆 😅 😂 🤣 😊 😇 🙂 🙃 😉 😍 🥰 😘 😋 😛 😜 🤪 🤨 🧐 🤓 😎 🥳 😏 😒 😔 😕 🙁 😣 😖 😫 😩 🥺 😢 😭 😤 😠 😡 🤬 🤯 😳 🥵 🥶 😱 😨 😰 "
            "🤗 🤔 🤭 🤫 😶 😐 😑 😬 🙄 😮 🥱 😴 🤤 😵 🤐 🤢 🤮 🤧 😷 🤒 🤠 😈 👿 🤡 👻 💀 👽 🤖 💩 😺 😹 😻 👍 👎 👌 ✌️ 🤞 🤟 🤘 👊 ✊ 👏 🙌 🙏 💪 👀 👋 🫡 "
            "❤️ 🧡 💛 💚 💙 💜 🖤 🤍 💔 💯 💥 💫 💤 🔥 ⭐ ✨ 🎉 🎊 🎁 🏆 🎮 🕹️ 🎲 🎯 🎵 🎧 📷 💻 📁 📎 🔒 🔑 ⚡ ☀️ 🌙 🌈 ☔ ❄️ 🐶 🐱 🐸 🐢 🐍 🦊 🐻 🐼 🍕 🍔 🍟 🌭 🍿 🍩 🍺 ☕ ✅ ❌ ❓ ❗ ⏰ 🚀";
        setObjectName("faces"), setAttribute(Qt::WA_TranslucentBackground);
        auto *v = new QVBoxLayout(this);
        auto *a = new QScrollArea;
        auto *w = new QWidget;
        auto *g = new QGridLayout(w);
        v->setContentsMargins(8, 8, 4, 8), v->addWidget(a), a->setWidget(w), a->setWidgetResizable(true), a->viewport()->setAutoFillBackground(false), w->setAutoFillBackground(false), a->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        g->setContentsMargins(0, 0, 4, 0), g->setSpacing(1);
        int n = 0;
        QFont f = sized(font(), 1.5);
        for (const QString &e : QString::fromUtf8(all).split(' ')) {
            auto *b = new QToolButton;
            b->setText(e), b->setFont(f), b->setFixedSize(36, 36), b->setAutoRaise(true), b->setFocusPolicy(Qt::NoFocus);
            g->addWidget(b, n / 8, n % 8), n++;
            connect(b, &QToolButton::clicked, this, [this, e] { pick(e); });
        }
        setFixedSize(8 * 37 + 28, 240);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.setPen(QColor(0x3a, 0x3d, 0x45)), g.setBrush(look::over), g.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 10, 10);
    }
};
// Where the person writes: grows up to six lines, Enter sends.
class Pen : public QPlainTextEdit {
public:
    std::function<void()> enter, undo; // undo: Backspace where there is no text
    std::function<void(const QMimeData *)> things; // files or a picture came in
    Pen()
    {
        setObjectName("pen"), setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded), setAcceptDrops(false), setTabChangesFocus(true);
        connect(this, &QPlainTextEdit::textChanged, this, &Pen::grow);
        grow();
    }
    void grow()
    {
        int n = qBound(1, int(document()->documentLayout()->documentSize().height()), 6);
        setFixedHeight(n * fontMetrics().lineSpacing() + 24);
    }
    void resizeEvent(QResizeEvent *e) override { QPlainTextEdit::resizeEvent(e), grow(); }
    void keyPressEvent(QKeyEvent *e) override
    {
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !(e->modifiers() & Qt::ShiftModifier)) return enter();
        if (e->key() == Qt::Key_Backspace && !e->isAutoRepeat() && document()->isEmpty() && undo) return undo();
        QPlainTextEdit::keyPressEvent(e);
    }
    static QStringList local(const QMimeData *m)
    {
        QStringList l;
        for (const QUrl &u : m->urls()) if (u.isLocalFile()) l << u.toLocalFile();
        return l;
    }
    // A screenshot, or a picture copied from a page: some browsers put its address
    // beside it. A picture beside real text, as of the cells of a table, is not meant.
    static bool picture(const QMimeData *m)
    {
        if (!m->hasImage()) return false;
        QString t = m->hasText() ? m->text().trimmed() : QString();
        return t.isEmpty() || (!t.contains(QRegularExpression("\\s")) && QRegularExpression("^(https?|file|data|blob):").match(t).hasMatch());
    }
    static bool holds(const QMimeData *m) { return m && (!local(m).isEmpty() || picture(m)); } // files copied in the file manager, or a picture
    bool canInsertFromMimeData(const QMimeData *m) const override { return holds(m) || QPlainTextEdit::canInsertFromMimeData(m); }
    void insertFromMimeData(const QMimeData *m) override
    {
        if (holds(m)) return things(m);
        QPlainTextEdit::insertFromMimeData(m);
    }
};
// What was pasted waits here, above the text, until Enter sends it.
class Basket : public QWidget {
public:
    struct Thing {
        QString path;       // a file that is there already
        QByteArray bytes;   // or a picture as it was copied
        QImage image;       // or one that still has to become a file
        QImage face;        // what is seen of it here
        QString name, tip;
    };
    std::vector<Thing> all;
    std::function<void()> news;
    enum { Tall = 58, Wide = 84, Chip = 168, Gap = 6, Most = 20 };
    Basket() { setMouseTracking(true), setAccessibleName(T("Ready to send", "Pronto para enviar")), hide(); }
    bool add(Thing t)
    {
        if (all.size() >= Most) return false;
        if (!t.face.isNull()) {
            qreal k = devicePixelRatioF();
            QSize s(int(Wide * k), int(Tall * k));
            t.face = t.face.scaled(s, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            t.face = t.face.copy(QRect(QPoint((t.face.width() - s.width()) / 2, (t.face.height() - s.height()) / 2), s)), t.face.setDevicePixelRatio(k);
        }
        return all.push_back(std::move(t)), changed(), true;
    }
    void remove(size_t i) { if (i < all.size()) all.erase(all.begin() + qsizetype(i)), over = -1, changed(); }
    std::vector<Thing> give() { auto l = std::move(all); all.clear(), over = -1, changed(); return l; }
private:
    int over = -1;
    bool cross = false; // the mouse is on the cross of it
    QRect place(size_t i) const
    {
        int x = 0, y = 0;
        for (size_t k = 0;; k++) {
            int w = all[k].face.isNull() ? Chip : Wide;
            if (x && x + w > width()) x = 0, y += Tall + Gap;
            if (k == i) return QRect(x, y, w, Tall);
            x += w + Gap;
        }
    }
    static QRect cross_of(const QRect &r) { return QRect(r.right() - 20, r.y() + 4, 17, 17); }
    void changed()
    {
        setVisible(!all.empty()), tall(), update();
        if (news) news();
    }
    void tall() { if (!all.empty()) setFixedHeight(place(all.size() - 1).bottom() + 1); }
    void resizeEvent(QResizeEvent *) override { tall(); }
    void at(const QPoint &p)
    {
        int was = over;
        bool c = cross;
        over = -1, cross = false;
        for (size_t i = 0; i < all.size(); i++) if (QRect r = place(i); r.contains(p)) over = int(i), cross = cross_of(r).contains(p);
        setCursor(cross ? Qt::PointingHandCursor : Qt::ArrowCursor), setToolTip(over < 0 ? QString() : cross ? T("Take it out", "Tirar") : all[size_t(over)].tip);
        if (over != was || cross != c) update();
    }
    void mouseMoveEvent(QMouseEvent *e) override { at(e->position().toPoint()); }
    void leaveEvent(QEvent *) override { over = -1, update(); }
    void mousePressEvent(QMouseEvent *e) override { at(e->position().toPoint()); if (e->button() == Qt::LeftButton && cross) remove(size_t(over)); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        for (size_t i = 0; i < all.size(); i++) {
            const Thing &t = all[i];
            const QRect r = place(i);
            QPainterPath p;
            p.addRoundedRect(r, 8, 8), g.save(), g.setClipPath(p);
            if (!t.face.isNull()) g.drawImage(r.topLeft(), t.face);
            else {
                QFont a = sized(font(), .92, true), b = sized(font(), .85);
                g.fillRect(r, look::card), g.setPen(look::text), g.setFont(a), g.drawText(r.adjusted(11, 9, -24, 0), Qt::AlignLeft | Qt::AlignTop, QFontMetrics(a).elidedText(t.name, Qt::ElideMiddle, r.width() - 36));
                g.setPen(look::soft), g.setFont(b), g.drawText(r.adjusted(11, 0, -10, -9), Qt::AlignLeft | Qt::AlignBottom, t.tip.section("  ·  ", 1));
            }
            g.restore(), g.setPen(QPen(look::line, 1)), g.setBrush(Qt::NoBrush), g.drawPath(p);
            const QRectF c = QRectF(cross_of(r));
            bool hot = int(i) == over && cross;
            g.setPen(Qt::NoPen), g.setBrush(hot ? look::text : QColor(24, 25, 28, 225)), g.drawEllipse(c);
            g.setPen(QPen(hot ? look::back : look::text, 1.4, Qt::SolidLine, Qt::RoundCap));
            for (double k : {-1., 1.}) g.drawLine(c.center() + QPointF(-2.8, -2.8 * k), c.center() + QPointF(2.8, 2.8 * k));
        }
    }
};

class ChatWindow;
// All the chats, and the files on their way: they go on when a window closes.
class Chats : public QObject {
public:
    Service *s;
    VoiceCall *voice;
    QHash<QString, QList<ItemP>> all;
    QHash<QString, ChatWindow *> windows;
    QHash<QString, QList<ItemP>> groups;   // the same, of whole networks: see group_ui.h
    QHash<QString, QWidget *> rooms;
    QHash<QString, QString> paths; // the files I offered
    QTimer beat;
    QString reading;
    bool closed = false;           // no window is left, only files on their way
    bool moving = false;           // a window goes away for a moment, to come back larger
    std::function<void()> bye = [] { QCoreApplication::quit(); };
    explicit Chats(Service *sv);
    ~Chats() override;
    static QSettings &file() { static QSettings f("elo", "elo"); return f; }
    // The service sends the chat history when a window starts, including old
    // offers. Only accept files that arrived here after the user opted in.
    static qint64 auto_since(const QString &id)
    {
        // A fresh installation can have the same home directory as the old one.
        if (id.isEmpty() || file().value("files/autoFor").toString() != id) return 0;
        return file().value("files/autoSince", 0).toLongLong();
    }
    static bool ask() { return file().value("files/ask", true).toBool(); }
    static QString folder()
    {
        QString d = file().value("files/folder").toString();
        if (d.isEmpty()) d = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        return d.isEmpty() ? QDir::homePath() : d;
    }
    enum { Offers = 30 * 60000 };  // how long a file for a group stays offered once no window is left
    QElapsedTimer closed_at;
    bool shows_media = show_media();
    void no_window()
    {
        closed = true, closed_at.start();
        QTimer::singleShot(Offers + 1000, this, &Chats::leave), leave();
    }
    void only_serve() // the tray woke us for a transfer or remote access
    {
        closed = moving = true, closed_at.start();
        QTimer::singleShot(15000, this, [this] { moving = false, leave(); });
    }
    bool busy() const
    {
        if (voice->busy() || mine || serving || !writing.isEmpty()) return true;
        for (const auto &l : all) for (const ItemP &i : l) if (i->open() && (i->mine || i->job)) return true;
        for (const auto &l : groups) for (const ItemP &i : l) {
            if (!i->sends.empty() || (i->open() && i->job)) return true;
            if (i->offered() && paths.contains(i->key.mid(8)) && (!i->reach || i->got < i->reach) && !(closed && closed_at.hasExpired(Offers))) return true;
        }
        return false;
    }
    std::vector<std::shared_ptr<Job>> jobs() const // the files on their way
    {
        std::vector<std::shared_ptr<Job>> j;
        for (const auto *h : {&all, &groups}) for (const auto &l : *h) for (const ItemP &i : l) {
            if (i->job) j.push_back(i->job);
            j.insert(j.end(), i->sends.begin(), i->sends.end());
        }
        return j;
    }
    void said(const QJsonObject &o);
    void show(const QString &peer);
    void look_again(); // which chat is in front of the person
    void offer(const QString &peer, const QStringList &files, std::function<void(QString)> bad);
    // Pictures that were pasted become files in a folder of Elo, and stay there
    // while a chat shows them.
    static QString pasted() { return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/pasted"; }
    void send_pasted(const QString &peer, Basket::Thing t, std::function<void(QString)> bad);
    void sweep();
    QSet<QString> writing;          // the ones on their way to the disk
    void accept(const QString &peer, const ItemP &i, QWidget *over, std::function<void(QString)> bad);
    void start(const QString &peer, const ItemP &i, const QString &path, bool replace, std::function<void(QString)> bad);
    void drop(const QString &peer, const ItemP &i) { i->net.isEmpty() || !i->mine ? s->send(order("drop", peer, i)) : s->send("gunoffer " + i->net + " " + i->key.mid(8)); }
    // "take" and the others of a friend; of a group they say whose file it is
    static QString order(const QString &what, const QString &peer, const ItemP &i) { return i->net.isEmpty() ? what + " " + peer + " " + i->key : (what == "take" ? QString("gfetch") : "g" + what) + " " + i->net + " " + i->from() + " " + i->key.mid(8); }
    // my screen, shown to one friend or one group at a time
    struct Share {
        QString peer, key;             // key: empty until the person chose what to show
        bool window = false;
        Capture::Want want;            // what goes out now
        std::shared_ptr<Capture> from, next; // these end in the thread of the interface, whoever lets go of them last. next: takes the place of the other when it is ready
        std::shared_ptr<ScreenJob> job = std::make_shared<ScreenJob>();
        std::shared_ptr<Crowd> crowd;  // a group: peer is the network, and these are who watches
        std::unique_ptr<Hearing> ear;  // its sound; the last one, since it speaks to the job
        QElapsedTimer began;
        Share() : ear(Hearing::make()) { ear->out = [j = job.get()](const int16_t *pcm, unsigned n) { j->sound.feed(pcm, n); }; }
        ~Share() { job->stop = true, job->shows({}), ear.reset(); }
    };
    std::unique_ptr<Share> mine;
    bool asked(const QString &peer) const { for (const ItemP &i : all.value(peer)) if (i->mine && !i->remote.isEmpty() && i->open()) return true; return false; } // to use that PC
    // this PC, while a friend uses it: one at a time
    struct Serve {
        QString peer;
        ItemP item;                    // of the request
        int can = 0;                   // what may be used
        bool heard = false;            // the sound of this PC goes there
        std::shared_ptr<control::Admin> admin; // Windows: the helper for what belongs to the administrator, while that is allowed
        bool brings = false;           // it is on its way
        control::Owner::Did did;       // what the person here does, for the owner below and for that helper
        bool asks = false;             // the desktop wants to hear a yes again
        std::atomic<bool> first{true}; // whoever sits here comes before the friend
        bool waits = false;            // and is doing something now, as the friend was told
        QTimer quiet;                  // looks whether that is over
        Capture::Want want;
        std::shared_ptr<Capture> from, next; // as those of my own screen
        std::shared_ptr<ScreenJob> job = std::make_shared<ScreenJob>();
        std::unique_ptr<Hearing> ear;
        std::unique_ptr<QWidget> sign;  // over everything, see Presence
        std::unique_ptr<Awake> awake;
        std::unique_ptr<control::Owner> owner;  // these two say what that person does
        std::unique_ptr<control::PadsIn> pads;
        Serve() : ear(Hearing::make())
        {
            quiet.setSingleShot(true), job->puppet = std::make_shared<control::Puppet>();
            ear->out = [j = job.get()](const int16_t *pcm, unsigned n) { j->sound.feed(pcm, n); };
        }
        ~Serve() { owner.reset(), pads.reset(), admin ? admin->end() : void(), job->stop = true, job->puppet->allow(0), job->shows({}), ear.reset(); }
        void hear() // the talk apps bring the voice of the friend back: without them, where the system can
        {
            QString why;
            if (!heard) ear->hear({}, 0, &why);
            else if (!ear->hear(Hearing::NoTalk, 0, &why)) ear->hear(Hearing::All, 0, &why);
        }
    };
    std::unique_ptr<Serve> serving;
    void ask_control(const QString &peer, bool admin = false);          // may I use that PC?
    void ask_control(const QString &peer, QWidget *at, std::function<void()> then); // the same, and how, when there is a choice
    // This friend may also use what belongs to the administrator here, always or for this time: Windows asks the person
    void allow_admin(QWidget *over, const QString &peer, const QString &key, std::function<void(bool)> done);
    void deny_admin(const QString &peer, const QString &key) { s->send("admin off " + peer + (key.isEmpty() ? QString() : " " + key)); }
    bool uses(const QString &peer) const                                // I am doing it. Two who use each other would send every key round and round
    {
        for (const ItemP &i : all.value(peer)) if (!i->remote.isEmpty() && i->mine && i->job && i->open()) return true;
        return false;
    }
    void ask_serve(const QString &peer, const ItemP &i, QWidget *over); // a friend asks for this one: what may be used
    void ask_serving(QWidget *over);                                    // the same, while it goes on
    void serve(const QString &peer, const ItemP &i, int can, bool sound, bool first);
    void unserve(const QString &why = {});
    void comes_first(bool yes);                                         // whoever sits here, before the friend
    void settle(std::function<void(QString)> done);                     // the question of the desktop, now and not when the friend comes in
    std::shared_ptr<Capture> settling;
    struct Watching { QString net, key; std::shared_ptr<ScreenJob> job; QPointer<QWidget> view; bool opened = false; };
    enum { ScreensMost = 8 };
    std::vector<std::shared_ptr<Watching>> seeing; // the screens that others show to a group, and I watch
    Watching *sees(const QString &key) const { for (const auto &w : seeing) if (w->key == key) return w.get(); return nullptr; }
    bool is_group(const QString &id) const { return rooms.contains(id) || !net_of(s, id).isEmpty(); }
    QString named(const QString &id) const { QJsonObject n = net_of(s, id); return n.isEmpty() ? called(friend_of(s, id)) : n["name"].toString(); }
    void group_said(const QJsonObject &o);
    void group_put(const ItemP &i);
    void group_joined(const QString &net, const QString &peer);
    void show_group(const QString &net);
    void group_state();
    void group_complain(const QString &net, const QString &e);
    void group_watcher(const QString &peer, quint16 port, const QByteArray &token);
    void group_wanted(const QString &peer, const QString &net, const QString &key, quint16 port, const QByteArray &token);
    void put(const QString &peer, const ItemP &i); // into its window, when it is open
    void watch_group(const QString &net, const QString &peer, const QString &key, std::function<void(QString)> bad);
    void ask_share(const QString &peer, QWidget *over);
    void share(const QString &peer, const Capture::Want &w, int height);
    void unshare();
    void ask_change(QWidget *over); // of what goes out now
    void change(const Capture::Want &w, int height, bool other); // without stopping it. other: from another screen or window
    void watch(const QString &peer, const ItemP &i, std::function<void(QString)> bad);
    qint64 sharing() const; // seconds that it is live; -1: nobody watches yet
private:
    void show_this(const Capture::Want &w);
    void bring(bool again);
    void rights();
    void tell_facts();
    void waiting();
    void use(const QString &peer, const ItemP &i, quint32 to, quint16 port, const QByteArray &token);
    static void run_away(Capture *c) { QMetaObject::invokeMethod(qApp, [c] { delete c; }, Qt::QueuedConnection); } // they end in the thread of the interface
    void tell_group();
    void placed(const ItemP &i, const QJsonObject &o, const QString &key, const QString &tell);
    void auto_download(const QString &peer, const ItemP &i);
    void save_in_folder(const QString &peer, const ItemP &i, std::function<void(QString)> bad);
    void complain(const QString &peer, const QString &e);
    bool open_door(const QString &peer, const ItemP &i, std::shared_ptr<Job> job, std::function<Job::End(Job &, int door, quint32 from)> f, std::function<void(QString)> bad);
    void run(const QString &peer, const ItemP &i, std::function<Job::End(Job &)> f)
    {
        i->clock.start(), i->last = 0, i->speed = 0;
        std::thread([j = i->job, f] { j->end = f(*j); }).detach();
        beat.start(), changed(peer, i);
    }
    void changed(const QString &peer, const ItemP &i);
    void tick();
    void leave()
    {
        if (!closed || moving || busy()) return;
        for (QWidget *w : QApplication::topLevelWidgets()) if (w->isVisible()) return void(closed = false);
        bye();
    }
};

#include "room_ui.h"
#include "remote_ui.h"

class ChatWindow : public Room {
public:
    Avatar *avatar = new Avatar(36);
    Glyph *phone = new Glyph(Glyph::Phone, T("Voice call", "Chamada de voz")), *screen_ = new Glyph(Glyph::Screen, {}), *far_ = new Glyph(Glyph::Remote, {});
    CallBar *bar;
    QFrame *live = new QFrame, *used = new QFrame; // my screen, while it goes to this friend; this PC, while the friend uses it
    QLabel *live_text = label("", look::text, .96, true), *used_text = label("", look::text, .96, true);
    QTimer live_clock;
    QLabel *title = label("", look::text, 1.12, true), *sub = label("", look::soft, .92), *none = label("", look::faint, .95);
    Glyph *face = new Glyph(Glyph::Face, "Emoji"), *clip = new Glyph(Glyph::Clip, T("Send a file", "Mandar um arquivo")), *go = new Glyph(Glyph::Send, T("Send", "Enviar"));
    Faces *faces = nullptr;
    ChatWindow(Service *sv, Chats *cs, const QString &who) : Room(sv, cs, who)
    {
        setMinimumSize(300, 320), resize(400, fits(this, 540));
        auto *h = new QVBoxLayout;
        head->setContentsMargins(18, 0, 18, 0), head->setSpacing(6), head->addWidget(avatar), head->addSpacing(4), head->addLayout(h, 1);
        h->setSpacing(1), h->addWidget(title), h->addWidget(sub), head->addWidget(phone), head->addWidget(screen_), head->addWidget(far_), head->addWidget(words), head->addWidget(shut);
        for (Glyph *g : {phone, screen_, far_}) g->setFocusPolicy(Qt::TabFocus);
        connect(far_, &QAbstractButton::clicked, this, [this] { c->ask_control(id, far_, {}); });
        connect(screen_, &QAbstractButton::clicked, this, [this] { c->mine ? c->ask_change(this) : c->ask_share(id, this); });
        bar = new CallBar(c->voice, id);
        for (auto *b : bar->findChildren<QPushButton *>()) b->setFocusPolicy(Qt::TabFocus); // they go away: the cursor stays in the text
        under->addWidget(bar);
        auto strip = [this](QFrame *f, QLabel *text, std::function<void()> tune_, std::function<void()> halt_) {
            auto *lr = new QHBoxLayout, *lh = new QHBoxLayout(f);
            auto *tune = MyScreen::tune_button(), *halt = MyScreen::halt_button();
            f->setObjectName("call"), f->setStyleSheet("QFrame#call { background: #212327; border-radius: 10px; }"), f->hide();
            lh->setContentsMargins(9, 6, 9, 6), lh->addWidget(text, 1), lh->addWidget(tune), lh->addWidget(halt);
            lr->setContentsMargins(12, 0, 12, 0), lr->addWidget(f), column->addLayout(lr);
            for (auto [b, does] : {std::pair{tune, tune_}, std::pair{halt, halt_}}) b->setFocusPolicy(Qt::TabFocus), connect(b, &QPushButton::clicked, this, [does = does] { does(); });
            return tune;
        };
        strip(live, live_text, [this] { c->ask_change(this); }, [this] { c->unshare(), pen->setFocus(); });
        strip(used, used_text, [this] { c->ask_serving(this); }, [this] { c->unserve(), pen->setFocus(); })->setToolTip(T("What may be used, without stopping", "O que pode ser usado, sem parar"));
        connect(&live_clock, &QTimer::timeout, this, &ChatWindow::fill_live), live_clock.setInterval(1000);
        connect(phone, &QAbstractButton::clicked, this, [this] { c->voice->dial(id); });
        connect(c->voice, &VoiceCall::changed, this, &ChatWindow::fill);
        connect(c->voice, &VoiceCall::notice, this, [this](const QString &p, const QString &text) {
            if (id == p) toast->say(text);
        });
        connect(s, &Service::photoReady, avatar, [this] { avatar->showPeer(s, friend_of(s, id)); });
        title->setWordWrap(false), sub->setWordWrap(false);
        for (QLabel *l : {title, sub}) l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        none->setAlignment(Qt::AlignCenter), lines->addWidget(none), lines->addStretch(), column->addWidget(area, 1);
        auto *b = new QHBoxLayout;
        b->setContentsMargins(10, 0, 10, 0), b->setSpacing(4);
        b->addWidget(face, 0, Qt::AlignBottom), b->addWidget(clip, 0, Qt::AlignBottom), b->addWidget(pen, 1), b->addWidget(go, 0, Qt::AlignBottom), column->addWidget(waits), column->addLayout(b);
        for (Glyph *g : {face, clip, go}) g->setFixedSize(34, 38), g->setFocusPolicy(Qt::TabFocus); // a click leaves the cursor in the text
        toast = new Toast(this);
        pen->enter = [this] { send(); };
        connect(go, &QAbstractButton::clicked, this, [this] { send(); });
        connect(pen, &QPlainTextEdit::textChanged, this, [this] { go->setEnabled(ready()); });
        basket->news = [this] { waits->setVisible(!basket->all.empty()), go->setEnabled(ready()); };
        connect(face, &QAbstractButton::clicked, this, [this] {
            if (!faces) faces = new Faces(this), faces->pick = [this](const QString &e) { pen->insertPlainText(e); };
            faces->move(side->mapToGlobal(QPoint(10, pen->y() - faces->height() - 6))), faces->show();
        });
        connect(clip, &QAbstractButton::clicked, this, &Room::browse);
        connect(s, &Service::changed, this, &ChatWindow::fill);
        for (const ItemP &i : c->all.value(id)) put(i);
        fill(), pen->setFocus();
    }
    ~ChatWindow() override { c->windows.remove(id), QTimer::singleShot(0, c, [k = c] { k->look_again(); }); }
    // the screen of the friend; beside it mine, or the place for it
    void sync() override
    {
        bool on = stage->first<ScreenView>(), here = c->mine && c->mine->peer == id && !c->mine->key.isEmpty();
        bool shows = stage->count<ScreenView>() > stage->count<RemoteView>(); // beside a PC that I use there is no place for mine
        auto *m = stage->first<MyScreen>();
        auto *i = stage->first<Invited>();
        if (m && (!on || !here || m->j != c->mine->job)) stage->drop(m), m = nullptr;
        if (i && (!shows || c->mine || !screen_->isEnabled())) stage->drop(i), i = nullptr;
        if (on && here && !m) {
            m = new MyScreen(s, c->mine->job, [this] { c->ask_change(this); }, [this] { c->unshare(), pen->setFocus(); });
            m->how = [this] { return c->sharing() < 0 ? T("waiting", "esperando") : T("%1 watches", "%1 assistindo").arg(called(friend_of(s, id))); };
            stage->put(m);
        }
        if (shows && !c->mine && !i && screen_->isEnabled()) i = new Invited(s), i->pressed = [this] { c->ask_share(id, this); }, stage->put(i);
        open(on), live->setVisible(c->mine && c->mine->peer == id && !on);
    }
    void close_screens() override { while (auto *v = stage->first<ScreenView>()) stage->tiles.removeAll(v), v->hide(), v->close(); sync(); }
    void put(const ItemP &i)
    {
        if (Bubble *b = shown.value(i->key)) return b->fill();
        if (!i->mine) said();
        Bubble *b;
        if (i->said()) b = new TextBubble(i);
        else b = file_bubble(i);
        if (i->mine) down = true;
        shown[i->key] = b, none->hide();
        lines->addWidget(b, 0, i->mine ? Qt::AlignRight : Qt::AlignLeft), b->fit(most());
        while (shown.size() > 500) { // the oldest ones leave the screen, as they left the memory of the service
            auto *o = dynamic_cast<Bubble *>(lines->itemAt(3)->widget());
            if (!o || o->i->open()) break;
            shown.remove(o->i->key), lines->removeWidget(o), o->deleteLater();
        }
    }
    void send()
    {
        QString t = pen->toPlainText().replace('\t', "    ").remove('\r').trimmed();
        if (!ready()) return;
        down = true, pen->clear();
        const QStringList parts = pieces(t);
        for (const QString &p : parts) s->send("say " + id + " " + QString(p).replace('\\', "\\\\").replace('\n', "\\n"), [w = QPointer<ChatWindow>(this), p](const QString &e) {
            if (!w || e.isEmpty()) return;
            w->toast->say(problem(e), true);
            if (w->pen->toPlainText().isEmpty()) w->pen->setPlainText(p);
        });
        post();
    }
    // One message has up to 1000 bytes: a longer text goes as several, cut where it hurts least.
    static QStringList pieces(QString t)
    {
        QStringList l;
        while (!t.isEmpty() && l.size() < 40) {
            qsizetype n = t.size();
            if (t.toUtf8().size() > 1000) {
                qsizetype low = 0;
                QTextBoundaryFinder f(QTextBoundaryFinder::Grapheme, t);
                for (qsizetype k = 0, size = 0; (k = f.toNextBoundary()) >= 0; low = k) if ((size += QStringView(t).mid(low, k - low).toUtf8().size()) > 1000) break;
                n = low > 0 ? low : 200;
                qsizetype at = t.lastIndexOf('\n', n - 1);
                if (at < n / 2) at = t.lastIndexOf(' ', n - 1);
                if (at >= n / 2) n = at + 1;
            }
            if (QString p = t.left(n).trimmed(); !p.isEmpty()) l << p;
            t.remove(0, n);
        }
        return l;
    }
    void fill() override
    {
        QJsonObject p = friend_of(s, id);
        avatar->showPeer(s, p);
        bool up = p["up"].toBool(), can = up && p["chat"].toBool();
        phone->setVisible(!c->voice->busy());
        phone->setEnabled(up && p["voice"].toBool());
        bool screens = p["screen"].toBool(), here = c->mine && c->mine->peer == id;
        screen_->setEnabled(here ? !c->mine->key.isEmpty() : up && screens && !c->mine), screen_->setAccessibleName(here ? T("Change what you share", "Trocar o que você mostra") : T("Share screen", "Compartilhar tela"));
        screen_->setToolTip(up && !screens ? problem("no_screen") : c->mine && !here ? T("Already sharing the screen", "A tela já está sendo compartilhada") : screen_->accessibleName());
        // the PC of the friend: asked for, or in use already
        bool there = p["remote"].toBool(), asked = c->asked(id), lets = p["lets"].toBool(), serves = c->serving && c->serving->peer == id;
        far_->setEnabled(up && there && !asked), far_->setAccessibleName(lets ? T("Use this PC", "Usar este PC") : T("Ask for remote access", "Pedir acesso remoto"));
        far_->setToolTip(up && !there ? problem("no_remote") : asked ? T("Remote access already asked for or open", "Acesso remoto já pedido ou aberto") : far_->accessibleName());
        used->setVisible(serves), fill_live(), here |= serves;
        if (here != live_clock.isActive()) here ? live_clock.start() : live_clock.stop();
        phone->setToolTip(up && !p["voice"].toBool() ? problem("no_voice") : T("Voice call", "Chamada de voz"));
        QString nm = p.isEmpty() ? title->property("full").toString() : called(p);
        int ms = p["ms"].toInt(-1);
        title->setProperty("full", nm), title->setText(title->fontMetrics().elidedText(nm, Qt::ElideRight, qMax(80, width() - 194 - (stage->isHidden() ? 0 : 72)))), setWindowTitle(nm);
        sub->setText(!up ? why(s->now["on"].toBool() ? p["hint"].toString() : "off", s->now) : T("Online", "Online") + "  ·  " + way(p) + (ms < 0 ? QString() : "  ·  " + (ms ? QString::number(ms) + " ms" : QString("< 1 ms"))));
        none->setText(T("Only the two of you can read this.\nIt is gone when Elo closes.", "Só vocês dois leem isto.\nSome quando o Elo fecha."));
        pen->setPlaceholderText(can ? T("Message", "Mensagem") : up ? T("Your friend needs Elo 0.6.0", "Seu amigo precisa do Elo 0.6.0") : T("Your friend is offline", "Seu amigo está offline"));
        if (pen->isEnabled() != can) {
            pen->setEnabled(can);
            if (can && isActiveWindow()) pen->setFocus();
        }
        face->setEnabled(can), clip->setEnabled(can), go->setEnabled(ready());
        sync();
    }
    void fill_live()
    {
        if (c->serving && c->serving->peer == id) {
            const ItemP &i = c->serving->item;
            used_text->setText(i->began.isValid() ? (c->serving->admin ? T("Using this PC as administrator", "Usando este PC como administrador") : T("Using this PC", "Usando este PC")) + "  ·  " + minutes(i->began.elapsed() / 1000) : T("Remote access", "Acesso remoto") + "  ·  " + T("starting", "iniciando"));
            used_text->setToolTip(c->serving->can ? T("May use: ", "Pode usar: ") + RemoteView::names_of(c->serving->can) : T("May only watch", "Pode só assistir"));
        }
        if (!c->mine || c->mine->peer != id) return;
        qint64 t = c->sharing();
        const auto &j = *c->mine->job;
        QString what = c->mine->window ? T("Your window", "Sua janela") : T("Your screen", "Sua tela");
        live_text->setText(t < 0 ? what + "  ·  " + T("waiting", "esperando") : what + "  ·  " + minutes(t));
        live->setToolTip(t < 0 || !j.w ? QString() : QString("%1 × %2  ·  %3 fps  ·  %4 Mbit/s").arg(j.w.load()).arg(j.h.load()).arg(j.rate.load()).arg(j.kbit / 1000., 0, 'f', 1));
    }
};

inline Chats::Chats(Service *sv) : QObject(sv), s(sv), voice(new VoiceCall(sv))
{
    connect(voice, &VoiceCall::changed, this, [this] { if (!voice->busy()) QTimer::singleShot(0, this, &Chats::leave); });
    connect(voice, &VoiceCall::ring, this, [this](const QString &id) {
        if (QApplication::activeWindow()) show(id);
    });
    beat.setInterval(200);
    connect(&beat, &QTimer::timeout, this, &Chats::tick);
    QTimer::singleShot(20000, this, &Chats::sweep); // by then the service said what every chat has
    connect(s, &Service::chat, this, &Chats::said);
    connect(s, &Service::wanted, this, &Chats::show);
    connect(s, &Service::group, this, &Chats::group_said);
    connect(s, &Service::group_joined, this, &Chats::group_joined);
    connect(s, &Service::group_watch, this, &Chats::group_watcher);
    connect(s, &Service::group_want, this, &Chats::group_wanted);
    connect(s, &Service::group_end, this, [this](const QString &what, const QString &why) { if (mine && mine->crowd && (what == "share" || why == "lost")) unshare(); });
    connect(s, &Service::changed, this, &Chats::group_state);
    connect(qApp, &QGuiApplication::lastWindowClosed, this, &Chats::no_window);
    connect(s, &Service::changed, this, [this] {
        if (shows_media != show_media()) { // chosen in the settings
            shows_media = !shows_media;
            for (auto *w : windows) for (Bubble *b : w->shown) b->fill();
            for (auto *w : rooms) for (Bubble *b : static_cast<Room *>(w)->shown) b->fill();
        }
        if (s->alive) return;
        for (const auto &j : jobs()) j->stop = true;
        for (auto &l : all) for (const ItemP &i : l) if (i->open()) i->state = "failed";
        for (auto &l : groups) for (const ItemP &i : l) if (i->sends.clear(), i->open() || i->offered()) i->state = i->mine ? "gone" : "failed";
        for (auto *w : windows) for (Bubble *b : w->shown) b->fill();
        for (auto *w : rooms) for (Bubble *b : static_cast<Room *>(w)->shown) b->fill();
        mine.reset(), serving.reset(), all.clear(), groups.clear(), reading.clear(); // a service that starts again remembers nothing
    });
}
inline Chats::~Chats()
{
    QElapsedTimer t; // a file that did not finish does not stay half written
    const auto l = jobs();
    for (const auto &j : l) j->stop = true;
    for (t.start(); t.elapsed() < 2500 && std::any_of(l.begin(), l.end(), [](const auto &j) { return j->end == Job::Running; }); ) QThread::msleep(20);
}
inline void Chats::changed(const QString &peer, const ItemP &i)
{
    if (i->live()) {
        if (i->state == "going" && !i->began.isValid()) i->began.start();
        if (!i->open() && i->began.isValid() && i->lasted < 0) i->lasted = i->began.elapsed() / 1000;
        if (!i->open() && mine && mine->key == i->key) mine->job->stop = true, mine.reset();
        if (!i->open() && serving && serving->item == i) serving.reset();
        if (!i->open() && i->job) if (auto *v = dynamic_cast<ScreenView *>(std::static_pointer_cast<ScreenJob>(i->job)->view.data())) v->over(); // not the tile of my own
        emit s->changed(); // the buttons of every window
    }
    put(peer, i);
}
inline void Chats::put(const QString &peer, const ItemP &i)
{
    if (!i->net.isEmpty()) return group_put(i);
    if (ChatWindow *w = windows.value(peer)) w->put(i);
}
// where the file is: the service remembers it for a window that opens later
inline void Chats::placed(const ItemP &i, const QJsonObject &o, const QString &key, const QString &tell)
{
    if (o.contains("path")) i->path = o["path"].toString();
    if (!i->mine || i->file.isEmpty() || !i->path.isEmpty() || !paths.contains(key)) return;
    i->path = paths.value(key), s->send(tell + " " + QDir::toNativeSeparators(i->path));
}
inline void Chats::said(const QJsonObject &o)
{
    QString peer = o["peer"].toString(), key = o["key"].toString(), was;
    QList<ItemP> &l = all[peer];
    ItemP i;
    for (const ItemP &x : l) if (x->key == key) i = x;
    if (!i) {
        l << (i = std::make_shared<Item>());
        i->key = key, i->mine = o["mine"].toBool(), i->text = o["text"].toString(), i->file = o["file"].toString(), i->screen = o["screen"].toString(), i->remote = o["remote"].toString(), i->at = qint64(o["at"].toDouble()), i->size = qint64(qBound(0., o["size"].toDouble(), 9e15));
        if (l.size() > 500 && !l[0]->open()) l.removeFirst();
    }
    was = i->state, i->state = o["state"].toString(), i->wish = o["wish"].toBool(), i->admin = o["admin"].toBool();
    placed(i, o, key, "path " + peer + " " + key);
    if (i->mine && i->state == "going" && was != "going" && o.contains("token")) { // accepted: call the window of the friend
        quint32 to = inet_addr(friend_of(s, peer)["ip"].toString().toLatin1().constData());
        quint16 port = quint16(o["port"].toInt());
        QByteArray token = QByteArray::fromHex(o["token"].toString().toLatin1());
        if (!i->remote.isEmpty()) return use(peer, i, to, port, token);
        if (mine && mine->key == key) {
            i->job = mine->job, i->job->token = token;
            run(peer, i, [to, port, j = mine->job](Job &) { return send_screen(j, to, port); });
            return leave();
        }
        i->job = std::make_shared<Job>();
        i->job->path = paths.value(key), i->job->size = i->size, i->job->token = token;
        if (paths.contains(key)) run(peer, i, [to, port](Job &j) { return send_file(j, to, port); });
    }
    if (i->job && !i->open() && i->state != "done") i->job->stop = true;
    changed(peer, i);
    if (was.isEmpty()) auto_download(peer, i);
    if (serving && serving->item == i) rights();
    if (!i->mine && i->state == "wait" && i->remote > "0" && !i->job) serve(peer, i, i->remote.toInt(), remote::file().value("remote/sound", true).toBool(), remote::first()); // the person said yes to this friend long ago
    leave();
}
static QString reason(int end)
{
    return end == Job::NoRoom ? T("The disk is full", "O disco encheu") : end == Job::NoWrite ? T("Could not write in that folder", "Não deu para gravar nessa pasta")
         : end == Job::NoRead ? T("The file could not be read", "Não deu para ler o arquivo") : end == Job::Changed ? T("The file changed after you offered it", "O arquivo mudou depois de oferecido") : QString();
}
inline void Chats::tick()
{
    bool left = false;
    auto fast = [](const ItemP &i, qint64 done) {
        qint64 t = i->clock.elapsed();
        if (t < 900) return;
        double now = double(qMax<qint64>(0, done - i->last)) * 1000 / double(t);
        i->speed = i->speed > 0 ? i->speed * .6 + now * .4 : now, i->last = done, i->clock.restart();
    };
    for (auto &l : groups) for (const ItemP &i : QList<ItemP>(l)) if (!i->sends.empty()) { // copies of a file of mine
        qint64 done = 0;
        for (size_t k = i->sends.size(); k-- > 0;) {
            auto j = i->sends[k];
            int end = j->end;
            if (!end) { done += j->done, left = true; continue; }
            if (end == Job::Fine) i->got++;
            else if (end == Job::NoRead || end == Job::Changed) i->why = reason(end), s->send("gunoffer " + i->net + " " + i->key.mid(8));
            i->sends.erase(i->sends.begin() + qsizetype(k)), i->last = 0, i->clock.restart();
        }
        if (i->sends.empty()) i->speed = 0;
        else if (i->last > done) i->last = done;
        fast(i, done), put(i->net, i);
    }
    for (auto *h : {&all, &groups}) for (auto it = h->begin(); it != h->end(); ++it) for (const ItemP &i : QList<ItemP>(it.value())) {
        if (!i->job || i->state != "going") continue;
        int end = i->job->end;
        if (!end) {
            left = true, fast(i, i->job->done);
        } else {
            i->why = reason(end);
            i->state = end == Job::Fine ? "done" : "failed"; // the service says it to the others
            s->send(order("filed", it.key(), i) + (end == Job::Fine ? " 1" : " 0"));
            if (end == Job::Fine && !i->mine && !i->live()) i->path = i->job->path, s->send(order("path", it.key(), i) + " " + QDir::toNativeSeparators(i->path));
        }
        changed(it.key(), i);
    }
    if (!left) beat.stop();
    leave();
}
inline void Chats::show(const QString &peer)
{
    if (is_group(peer)) return show_group(peer);
    ChatWindow *&w = windows[peer];
    if (!w) w = new ChatWindow(s, this, peer), w->show();
    else if (!w->isActiveWindow()) return to_front(w);
    w->raise(), w->activateWindow();
}
inline void Chats::look_again()
{
    QString now;
    for (auto i = windows.begin(); i != windows.end(); ++i) if (i.value()->isActiveWindow()) now = i.key();
    for (auto i = rooms.begin(); i != rooms.end(); ++i) if (i.value()->isActiveWindow()) now = i.key();
    if (now != reading && s->alive) reading = now, s->send("reading " + now);
}
inline void Chats::offer(const QString &peer, const QStringList &files, std::function<void(QString)> bad)
{
    for (const QString &p : files) {
        QFileInfo f(p);
        if (f.isDir()) {
            bad(T("A folder does not go as it is. Compress it first.", "Pasta não vai direto. Compacte ela antes."));
            continue;
        }
        if (!f.isFile() || !f.isReadable()) {
            bad(T("Could not read ", "Não deu para ler ") + f.fileName());
            continue;
        }
        QByteArray k(8, 0);
        QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(k.data()), reinterpret_cast<quint32 *>(k.data() + 8));
        QString key = QString::fromLatin1(k.toHex()), name = f.fileName();
        while (name.toUtf8().size() > 190) { // the end says what kind of file it is
            QString end = f.suffix().size() < 12 && !f.suffix().isEmpty() ? "." + f.suffix() : QString();
            name = name.left(name.size() - end.size() - 1) + end;
        }
        paths[key] = f.absoluteFilePath();
        s->send(QString(is_group(peer) ? "goffer %1 %2 %3 " : "offer %1 %2 %3 ").arg(peer, key).arg(f.size()) + name, [bad](const QString &e) { if (!e.isEmpty()) bad(problem(e)); });
    }
}
inline void Chats::send_pasted(const QString &peer, Basket::Thing t, std::function<void(QString)> bad)
{
    if (!t.path.isEmpty()) return offer(peer, QStringList(t.path), bad);
    QDir().mkpath(pasted()), QFile::setPermissions(pasted(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QString to = pasted() + "/" + t.name, name = to;
    for (int n = 2; QFileInfo::exists(to) || writing.contains(to); n++) to = other_name(name, n);
    writing << to; // a large one takes a moment
    std::thread([this, peer, to, bad, t = std::move(t)] {
        QFile f(to);
        bool ok = f.open(QIODevice::WriteOnly) && f.setPermissions(QFile::ReadOwner | QFile::WriteOwner) && (t.bytes.isEmpty() ? t.image.save(&f, "PNG") : f.write(t.bytes) == t.bytes.size()) && f.flush();
        if (f.close(); !ok) f.remove();
        QMetaObject::invokeMethod(qApp, [this, peer, to, bad, ok] {
            writing.remove(to);
            if (ok) offer(peer, QStringList(to), bad);
            else bad(T("Could not write the picture. Is the disk full?", "Não deu para gravar a imagem. O disco está cheio?"));
            leave();
        }, Qt::QueuedConnection);
    }).detach();
}
inline void Chats::sweep()
{
    if (!s->alive) return QTimer::singleShot(20000, this, &Chats::sweep);
    QSet<QString> used = writing;
    for (const QString &p : paths) used << QFileInfo(p).absoluteFilePath();
    for (const auto *h : {&all, &groups}) for (const auto &l : *h) for (const ItemP &i : l) if (!i->path.isEmpty()) used << QFileInfo(i->path).absoluteFilePath();
    for (const QFileInfo &f : QDir(pasted()).entryInfoList(QDir::Files)) if (!used.contains(f.absoluteFilePath()) && f.lastModified().secsTo(QDateTime::currentDateTime()) > 60) QFile::remove(f.absoluteFilePath());
}
inline void Chats::auto_download(const QString &peer, const ItemP &i)
{
    if (i->mine || i->file.isEmpty() || i->live() || i->state != "wait" || i->job) return;
    qint64 since = auto_since(s->now["id"].toString());
    if (since <= 0 || i->at <= since) return;
    save_in_folder(peer, i, [this, peer, i](const QString &e) {
        i->why = e, put(peer, i), leave(); // the person can still accept it by hand
    });
}
inline void Chats::save_in_folder(const QString &peer, const ItemP &i, std::function<void(QString)> bad)
{
    QString dir = folder();
    if (!QDir().mkpath(dir)) return bad(reason(Job::NoWrite));
    start(peer, i, QDir(dir).filePath(QFileInfo(i->file).fileName()), false, bad);
}
inline void Chats::accept(const QString &peer, const ItemP &i, QWidget *over, std::function<void(QString)> bad)
{
    if (!ask()) return save_in_folder(peer, i, bad);
    QString name = QFileInfo(i->file).fileName(), dir = file().value("files/last", folder()).toString();
    if (!QDir(dir).exists() && (dir != folder() || !QDir().mkpath(dir))) dir = folder(), QDir().mkpath(dir);
    auto *d = new QFileDialog(over, T("Save the file", "Salvar o arquivo"), dir);
    d->setAttribute(Qt::WA_DeleteOnClose), d->setAcceptMode(QFileDialog::AcceptSave), d->setFileMode(QFileDialog::AnyFile), d->selectFile(name);
    connect(d, &QFileDialog::fileSelected, this, [this, peer, i, bad](const QString &p) {
        file().setValue("files/last", QFileInfo(p).path());
        start(peer, i, p, QFileInfo::exists(p), bad); // else another one with this name may come in before it
    });
    d->open();
}
inline void Chats::start(const QString &peer, const ItemP &i, const QString &path, bool replace, std::function<void(QString)> bad)
{
    if (!i->net.isEmpty() && (i->state == "cancelled" || i->state == "failed") && i->job && i->job->end != Job::Running) i->job.reset();
    else if (i->state != "wait") return;
    if (i->job) return;
    i->why.clear();
    QStorageInfo disk(QFileInfo(path).path());
    if (disk.isValid() && disk.bytesAvailable() < i->size) return bad(T("It does not fit there. Missing ", "Não cabe aí. Faltam ") + bytes_of(double(i->size - disk.bytesAvailable())));
    auto job = std::make_shared<Job>();
    job->path = path, job->replace = replace, job->size = i->size;
    open_door(peer, i, job, [](Job &j, int door, quint32 from) { return receive_file(j, door, from); }, bad);
}
// The friend gets a port and a password, and its window calls this one.
inline bool Chats::open_door(const QString &peer, const ItemP &i, std::shared_ptr<Job> job, std::function<Job::End(Job &, int, quint32)> f, std::function<void(QString)> bad)
{
    sockaddr_in a{};
    size_of_address n = sizeof a;
    a.sin_family = AF_INET, a.sin_addr.s_addr = inet_addr(s->now["ip"].toString().toLatin1().constData());
    int door = new_socket(true);
    if (::bind(door, reinterpret_cast<sockaddr *>(&a), sizeof a) || ::listen(door, 4) || ::getsockname(door, reinterpret_cast<sockaddr *>(&a), &n)) return hang_up(door), bad(T("Could not open a port for your friend", "Não deu para abrir uma porta para o seu amigo")), false;
    QByteArray t(16, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(t.data()), reinterpret_cast<quint32 *>(t.data() + 16));
    i->job = job, job->token = t;
    quint32 from = inet_addr(friend_of(s, i->net.isEmpty() ? peer : i->from())["ip"].toString().toLatin1().constData());
    s->send(order("take", peer, i) + QString(" %1 ").arg(ntohs(a.sin_port)) + t.toHex(), [this, peer, i, door, from, f, bad](const QString &e) {
        if (!e.isEmpty()) return hang_up(door), i->job->stop = true, i->job.reset(), bad(problem(e));
        run(peer, i, [door, from, f](Job &j) { return f(j, door, from); });
    });
    return true;
}

// ----------------------------------------------------------------- the screen
inline void Chats::complain(const QString &peer, const QString &e)
{
    if (rooms.contains(peer)) return group_complain(peer, e);
    if (ChatWindow *w = windows.value(peer)) w->toast->say(e, true);
}
inline void Chats::ask_share(const QString &peer, QWidget *over)
{
    QString why;
    if (mine) return;
    if (!Capture::possible(&why)) return complain(peer, why);
    auto *d = new ShareDialog(over, is_group(peer) ? QString() : called(friend_of(s, peer)));
    d->setAttribute(Qt::WA_DeleteOnClose), d->setModal(true);
    d->go = [this, peer](const Capture::Want &w, int height, bool) { share(peer, w, height); };
    d->open();
}
inline void Chats::ask_change(QWidget *over)
{
    if (!mine || mine->key.isEmpty()) return;
    auto *d = new ShareDialog(over, is_group(mine->peer) ? QString() : called(friend_of(s, mine->peer)), &mine->want, mine->job->height);
    d->setAttribute(Qt::WA_DeleteOnClose), d->setModal(true);
    d->go = [this](const Capture::Want &w, int height, bool other) { change(w, height, other); };
    connect(s, &Service::changed, d, [this, d, j = mine->job.get()] { if (!mine || mine->job.get() != j) d->reject(); }); // it ended meanwhile
    d->open();
}
inline void Chats::share(const QString &peer, const Capture::Want &w, int height)
{
    if (mine) return;
    mine = std::make_unique<Share>();
    mine->peer = peer, mine->job->height = height, mine->job->fps = w.fps, mine->job->spend(ShareDialog::budget());
    emit s->changed();
    show_this(w);
}
// What this brings goes out as soon as it is ready: as the first one, or in the
// place of the one before, which goes on until then.
inline void Chats::show_this(const Capture::Want &w)
{
    mine->next = std::shared_ptr<Capture>(Capture::make(), [](Capture *c) { QMetaObject::invokeMethod(qApp, [c] { delete c; }, Qt::QueuedConnection); });
    Capture *c = mine->next.get();
    auto end = [this](const QString &e) {
        QString peer = mine->peer;
        mine.reset(), emit s->changed();
        if (!e.isEmpty()) complain(peer, e);
        leave();
    };
    c->failed = [this, c, end](const QString &e) {
        if (!mine || mine->next.get() != c) return;
        if (!mine->from) return end(e);
        mine->next.reset(), emit s->changed(); // the person changed their mind, or it cannot be shown: the other one goes on
        if (!e.isEmpty()) complain(mine->peer, e);
    };
    c->over = [this, c] {
        if (mine && mine->from.get() == c) unshare();
        else if (mine && mine->next.get() == c) mine->next.reset();
    };
    c->ready = [this, c, end, w](bool window) { // the person chose
        if (!mine || mine->next.get() != c) return;
        QString why;
        bool first = !mine->from, hears = w.sound == mine->want.sound && w.sound != Hearing::Window && !first;
        if (!hears && !mine->ear->hear(w.sound, w.target, &why)) {
            if (first) return end(why);
            complain(mine->peer, why); // the sound of before goes on
        } else mine->want.sound = w.sound;
        mine->want.fps = mine->job->fps, mine->want.target = w.target, mine->want.window = w.window, mine->window = window;
        mine->from = std::move(mine->next), mine->job->shows(mine->from);
        if (mine->want.fps != w.fps) mine->from->speed(mine->want.fps); // changed while the desktop was asking
        if (!first) return tell_group(), emit s->changed();
        QByteArray k(8, 0); // now the others hear of it
        QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(k.data()), reinterpret_cast<quint32 *>(k.data() + 8));
        mine->key = QString::fromLatin1(k.toHex());
        if (is_group(mine->peer)) {
            mine->crowd = std::make_shared<Crowd>(), mine->began.start();
            std::thread([j = mine->job, crowd = mine->crowd] { j->end = send_crowd(j, *crowd); }).detach();
        }
        s->send(QString(mine->crowd ? "gshare %1 %2 %3" : "share %1 %2 %3").arg(mine->peer, mine->key).arg((window ? 1 : 0) | (w.sound.isEmpty() ? 0 : 2)), [this, end, j = mine->job.get()](const QString &e) {
            if (!e.isEmpty() && mine && mine->job.get() == j) end(problem(e));
        });
        emit s->changed();
    };
    c->start(w);
}
inline void Chats::change(const Capture::Want &w, int height, bool other)
{
    if (!mine || mine->key.isEmpty()) return;
    mine->job->height = height, mine->job->fps = w.fps, mine->job->spend(ShareDialog::budget());
    if (std::exchange(mine->want.fps, w.fps) != w.fps) mine->from->speed(w.fps);
    if (other) return show_this(w);
    if (w.sound == mine->want.sound) return;
    if (QString why; !mine->ear->hear(w.sound, mine->want.target, &why)) return complain(mine->peer, why);
    mine->want.sound = w.sound, tell_group();
}
// who looks at the group later sees what goes out now
inline void Chats::tell_group()
{
    if (mine && mine->crowd) s->send(QString("gshare %1 %2 %3").arg(mine->peer, mine->key).arg((mine->window ? 1 : 0) | (mine->want.sound.isEmpty() ? 0 : 2)));
}
inline void Chats::unshare()
{
    if (!mine) return;
    QString peer = mine->peer, key = mine->key;
    bool group = !!mine->crowd;
    mine->job->stop = true, mine.reset(); // the picture stops here and now, whatever the service answers
    if (!key.isEmpty()) s->send(group ? QString("gunshare") : "drop " + peer + " " + key);
    emit s->changed();
    leave();
}
inline qint64 Chats::sharing() const
{
    if (mine && mine->crowd) return mine->began.elapsed() / 1000;
    if (mine) for (const ItemP &i : all.value(mine->peer)) if (i->key == mine->key && i->began.isValid()) return i->began.elapsed() / 1000;
    return -1;
}
inline void Chats::watch(const QString &peer, const ItemP &i, std::function<void(QString)> bad)
{
    if (i->state != "wait" || i->job) return;
    auto job = std::make_shared<ScreenJob>();
    if (!open_door(peer, i, job, [w = std::weak_ptr<ScreenJob>(job)](Job &, int door, quint32 from) {
        auto k = w.lock();
        return k ? watch_screen(k, door, from) : (hang_up(door), Job::Broken);
    }, bad)) return;
    bool sound = i->screen.contains("sound");
    if (sound) job->sound.play(file().value("voice/output").toByteArray().toStdString());
    ChatWindow *&w = windows[peer];
    if (!w) w = new ChatWindow(s, this, peer), w->show();
    auto *v = new ScreenView(s, i->key, peer, job, sound);
    v->bye = [this, peer, i] { if (i->open()) drop(peer, i); QTimer::singleShot(0, this, &Chats::leave); };
    w->seat(v);
}

// -------------------------------------------------------------- the use of a PC
inline void Chats::ask_control(const QString &peer, QWidget *at, std::function<void()> then)
{
    const QJsonObject f = friend_of(s, peer);
    if (!f["admin"].toBool()) return ask_control(peer), then ? then() : void();
    auto *m = new QMenu(at);
    m->setAttribute(Qt::WA_DeleteOnClose), m->setWindowFlag(Qt::FramelessWindowHint), m->setAttribute(Qt::WA_TranslucentBackground);
    for (bool as : {false, true}) connect(m->addAction(remote::name_of(f, as)), &QAction::triggered, this, [this, peer, as, then] { ask_control(peer, as), then ? then() : void(); });
    m->popup(at->mapToGlobal(QPoint(0, at->height() + 4)));
}
inline void Chats::ask_control(const QString &peer, bool admin)
{
    if (serving && serving->peer == peer) return complain(peer, T("This friend is using your PC now. One of you at a time.", "Este amigo está usando o seu PC agora. Um de cada vez."));
    QByteArray k(8, 0);
    QRandomGenerator::system()->generate(reinterpret_cast<quint32 *>(k.data()), reinterpret_cast<quint32 *>(k.data() + 8));
    s->send("control " + peer + " " + k.toHex() + (admin ? " 1" : ""), [this, peer](const QString &e) {
        if (!e.isEmpty()) complain(peer, e == "busy" ? T("You already asked, or are using that PC.", "Você já pediu, ou está usando esse PC.") : problem(e));
    });
}
// the friend said yes: this window calls the other one
inline void Chats::use(const QString &peer, const ItemP &i, quint32 to, quint16 port, const QByteArray &token)
{
    auto job = std::make_shared<ScreenJob>();
    job->wire = std::make_unique<Wire>(), job->token = token, i->job = job;
    ChatWindow *&w = windows[peer];
    if (!w) w = new ChatWindow(s, this, peer), w->show();
    auto *v = new RemoteView(s, i->key, peer, job);
    v->bye = [this, peer, i] { if (i->open()) drop(peer, i); QTimer::singleShot(0, this, &Chats::leave); };
    run(peer, i, [to, port, job](Job &) { return use_screen(job, to, port); });
    w->seat(v), w->chat(false), v->setFocus();
}
inline void Chats::ask_serve(const QString &peer, const ItemP &i, QWidget *over)
{
    QString why;
    if (i->state != "wait" || i->job) return;
    if (serving) return complain(peer, T("Somebody is using this PC already.", "Alguém já está usando este PC."));
    if (uses(peer)) return complain(peer, T("You are using the PC of this friend now. Leave it first.", "Você está usando o PC deste amigo agora. Saia dele antes."));
    if (!Capture::possible(&why)) return complain(peer, why);
    auto *d = new ControlDialog(over, called(friend_of(s, peer)), remote::usual(), remote::file().value("remote/sound", true).toBool(), remote::first(), false, i->wish);
    d->setAttribute(Qt::WA_DeleteOnClose), d->setModal(true);
    d->go = [this, d, peer, i](int can, bool sound, bool first) {
        if (i->admin && !d->admin->isChecked()) deny_admin(peer, i->key); // a yes to Windows, and then another mind
        serve(peer, i, can, sound, first);
    };
    d->as_admin = [this, d, peer, key = i->key](bool on, std::function<void(bool)> done) { on ? allow_admin(d, peer, key, done) : deny_admin(peer, key); };
    connect(s, &Service::changed, d, [d, i] { if (i->state != "wait") d->reject(); }); // the friend gave up meanwhile
    d->open();
}
inline void Chats::ask_serving(QWidget *over)
{
    if (!serving) return;
    auto *d = new ControlDialog(over, called(friend_of(s, serving->peer)), serving->can, serving->heard, serving->first, true, serving->item->admin);
    d->as_admin = [this, d, peer = serving->peer, key = serving->item->key](bool on, std::function<void(bool)> done) { on ? allow_admin(d, peer, key, done) : deny_admin(peer, key); };
    d->setAttribute(Qt::WA_DeleteOnClose), d->setModal(true);
    d->go = [this, i = serving->item](int can, bool sound, bool first) {
        if (!serving || serving->item != i) return;
        serving->can = can, serving->job->puppet->allow(can);
        if (serving->first != first) comes_first(first);
        if (std::exchange(serving->heard, sound) != sound) serving->hear();
        tell_facts(), emit s->changed();
    };
    connect(s, &Service::changed, d, [this, d, i = serving->item] { if (!serving || serving->item != i) d->reject(); });
    d->open();
}
inline void Chats::serve(const QString &peer, const ItemP &i, int can, bool sound, bool first)
{
    if (i->state != "wait" || i->job) return;
    if (serving || uses(peer)) return void(s->send(order("drop", peer, i))); // one at a time
    serving = std::make_unique<Serve>();
    auto &v = *serving;
    v.peer = peer, v.item = i, v.can = can, v.heard = sound, v.want.away = true, v.want.fps = 60;
    v.job->fps = 60, v.job->spend(ShareDialog::budget());
    auto p = v.job->puppet;
    p->allow(can);
    // These come from the thread of the connection, for as long as it lasts. Only the last wish counts, however many come.
    struct Wish { std::atomic<int> screen{-1}, height{0}, fps{0}, share{-1}; std::atomic<bool> told{false}; };
    auto wish = std::make_shared<Wish>();
    auto soon = [this, wish, w = std::weak_ptr<ScreenJob>(v.job)] {
        if (!wish->told.exchange(true)) QMetaObject::invokeMethod(qApp, [this, wish, w] {
            wish->told = false;
            auto j = w.lock();
            if (!j || !serving || serving->job != j) return;
            auto &now = *serving;
            if (int n = wish->screen.exchange(-1); n >= 0 && now.from) now.from->screen(n);
            if (int s = wish->share.exchange(-1); s >= 0) {
                j->height = qBound(360, wish->height.load(), 4320), j->fps = now.want.fps = qBound(5, wish->fps.load(), 120), j->share = qMin(s, 2);
                if (now.from) now.from->speed(now.want.fps);
            }
            tell_facts();
        }, Qt::QueuedConnection);
    };
    p->screen = [wish, soon](int n) { wish->screen = n, soon(); };
    p->quality = [wish, soon](int height, int fps, int share) { wish->height = height, wish->fps = fps, wish->share = share, soon(); };
    // Whoever sits here, from the threads that look at it. The key that throws the
    // friend out works at once, whatever the window is doing.
    QObject::connect(&v.quiet, &QTimer::timeout, &v.quiet, [this] { waiting(); });
    v.did = [this, x = &v, w = std::weak_ptr<ScreenJob>(v.job)](bool alarm) {
        if (alarm) x->job->stop = true, x->job->puppet->allow(0);
        else if (!x->first || !x->job->puppet->here()) return;
        QMetaObject::invokeMethod(qApp, [this, alarm, w] {
            auto j = w.lock();
            if (!j || !serving || serving->job != j) return;
            if (!alarm) return waiting();
            s->send("out " + serving->peer), unserve(); // the icon says it, also with no window open
        }, Qt::QueuedConnection);
    };
    v.owner.reset(control::Owner::make(v.did));
    comes_first(first);
    if (control::Owner::possible()) QTimer::singleShot(8000, this, [this, w = std::weak_ptr<ScreenJob>(v.job)] { // the dialog promised it
        auto j = w.lock();
        if (j && serving && serving->job == j && !serving->owner->sees()) complain(serving->peer, T("Elo cannot notice your mouse and your keyboard on this PC. Your friend does not wait, and Ctrl+F3 does nothing. Stop ends it.", "Neste PC o Elo não consegue notar o seu mouse nem o seu teclado. O seu amigo não espera, e o Ctrl+F3 não funciona. O botão Parar encerra."));
    });
    emit s->changed();
    bring(false);
}
inline void Chats::comes_first(bool yes)
{
    auto &v = *serving;
    v.first = yes, v.pads.reset();
    if (yes) v.pads.reset(control::PadsIn::make([this, p = v.job->puppet](int n, const control::PadState &now) { if (p->here(n, now)) QMetaObject::invokeMethod(qApp, [this] { waiting(); }, Qt::QueuedConnection); }));
    else v.job->puppet->go_on();
    waiting();
}
// the friend waits, or not any more: only that is news there
inline void Chats::waiting()
{
    if (!serving) return;
    const int ms = serving->job->puppet->waits();
    if (ms) serving->quiet.start(ms);
    if (std::exchange(serving->waits, ms > 0) != (ms > 0)) tell_facts();
}
// The screen, and with it the mouse and the keyboard. again: the screens of this
// PC changed, and this one goes on in the place of the other.
inline void Chats::bring(bool again)
{
    auto &v = *serving;
    if (v.next) return;
    v.next = std::shared_ptr<Capture>(Capture::make(true), run_away), v.want.again = again;
    Capture *c = v.next.get();
    auto is = [this, c] { return serving && (serving->next.get() == c || serving->from.get() == c); };
    c->failed = [this, is](const QString &e) { if (is()) unserve(e); };
    c->over = [this, is] { if (is()) unserve(); };
    c->stale = [this, c] { if (serving && serving->from.get() == c) bring(true); };
    c->changed = [this, c] { if (serving && serving->from.get() == c) tell_facts(); };
    c->ready = [this, c](bool) {
        if (!serving || serving->next.get() != c) return;
        auto &w = *serving;
        const std::shared_ptr<Capture> old = std::move(w.from);
        w.from = std::move(w.next), w.asks = false, w.job->shows(w.from); // what the friend holds is let go by the old one
        if (old) old->admin({});
        w.from->admin(w.admin), tell_facts();
        if (old) return;
        if (!w.from->hands() && w.can & (control::Mouse | control::Keys)) complain(w.peer, T("This desktop does not let a program move the mouse or type, so your friend can only watch.", "Este ambiente não deixa um programa mexer no mouse nem digitar, então o seu amigo só consegue assistir."));
        w.hear(), w.awake = std::make_unique<Awake>(T("A friend is using this PC", "Um amigo está usando este PC"));
        if (Presence::can()) w.sign = std::make_unique<Presence>(called(friend_of(s, w.peer)), [this] { unserve(); }, bool(w.admin));
        open_door(w.peer, w.item, w.job, [k = std::weak_ptr<ScreenJob>(w.job)](Job &, int door, quint32 from) {
            auto j = k.lock();
            return j ? serve_screen(j, door, from) : (hang_up(door), Job::Broken);
        }, [this, i = w.item](const QString &e) { if (serving && serving->item == i) unserve(e); });
    };
    c->start(v.want);
    // GNOME ends it when a screen that it showed is turned off, and asks again. The friend has the last picture until then
    if (again) QTimer::singleShot(2500, this, [this, w = std::weak_ptr<Capture>(v.next)] { if (auto n = w.lock(); n && serving && serving->next == n) serving->asks = true, tell_facts(); });
}
// What belongs to the administrator of this PC too, or not any more. The service
// brings the helper for it, and only while the person allows it.
inline void Chats::rights()
{
#ifdef Q_OS_WIN
    auto &v = *serving;
    const ItemP i = v.item;
    auto has = [this](const std::shared_ptr<control::Admin> &a) {
        auto &w = *serving;
        if (w.admin == a) return;
        if (w.from) w.from->admin(a);
        if (w.admin) w.admin->end();
        w.admin = a;
        if (w.sign) static_cast<Presence *>(w.sign.get())->admin(bool(a));
        tell_facts(), emit s->changed();
    };
    if (!i->admin) return has({});
    if (v.admin || v.brings || i->state != "going") return;
    v.brings = true;
    s->send("admin hands " + v.peer + " " + i->key, [this, i, has](const QString &e) {
        // its pipes are open in this program by now, whatever happened meanwhile: they have to be closed again
        const bool here = serving && serving->item == i;
        auto stopped = [this, i] {
            QMetaObject::invokeMethod(qApp, [this, i] {
                if (!serving || serving->item != i || !i->admin) return;
                deny_admin(serving->peer, i->key), complain(serving->peer, T("The administrator access ended by itself. You can allow it again.", "O acesso de administrador parou sozinho. Você pode liberar de novo."));
            }, Qt::QueuedConnection);
        };
        const auto a = !e.isEmpty() && e[0].isDigit() ? control::Admin::make(e.toStdString(), here ? serving->did : control::Owner::Did(), stopped) : nullptr;
        if (!here) return;
        serving->brings = false;
        if (i->admin && a) return has(a);
        if (i->admin) deny_admin(serving->peer, i->key), complain(serving->peer, T("Windows did not let Elo go on as administrator, so your friend uses this PC without it.", "O Windows não deixou o Elo seguir como administrador, então o seu amigo usa este PC sem isso."));
    });
#endif
}
inline void Chats::allow_admin(QWidget *over, const QString &peer, const QString &key, std::function<void(bool)> done)
{
    remote::as_admin(over, peer + (key.isEmpty() ? QString() : " " + key), std::move(done));
}
// what the friend sees of this PC beside the picture
inline void Chats::tell_facts()
{
    if (!serving || !serving->from) return;
    auto &v = *serving;
    QJsonArray shapes;
    for (QSize z : v.from->screens()) shapes.append(QJsonArray{z.width(), z.height()});
    const int bars = v.from->barred(); // the versions before 0.27.0 only know whether
    QJsonObject o{{"can", v.from->hands() ? v.can : v.can & control::Pad}, {"screens", shapes}, {"screen", v.from->screen()}, {"pads", control::PadsOut::possible()}, {"barred", bars != Capture::Open}, {"bars", bars}, {"admin", bool(v.admin)},
                  {"height", v.job->height.load()}, {"fps", v.job->fps.load()}, {"share", v.job->share.load()}, {"sound", v.heard}, {"asks", v.asks}, {"wait", v.waits}};
    v.job->state(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
inline void Chats::unserve(const QString &why)
{
    if (!serving) return;
    const QString peer = serving->peer;
    const ItemP i = serving->item;
    serving.reset(); // nothing of the friend counts any more, whatever the service answers
    if (i->open()) s->send(order("drop", peer, i));
    if (!why.isEmpty()) complain(peer, why);
    emit s->changed();
    leave();
}
inline void Chats::settle(std::function<void(QString)> done)
{
    settling = std::shared_ptr<Capture>(Capture::make(true), run_away);
    Capture *c = settling.get();
    auto end = [this, c, done](const QString &e) { if (settling.get() == c) settling.reset(), done(e); };
    c->ready = [end](bool) { end({}); };
    c->failed = [end](const QString &e) { end(e.isEmpty() ? T("Without that yes, your desktop asks each time that this friend comes in.", "Sem essa permissão, o seu ambiente pergunta toda vez que esse amigo entrar.") : e); };
    Capture::Want w;
    w.away = w.settle = true;
    c->start(w);
}

#include "group_ui.h"
