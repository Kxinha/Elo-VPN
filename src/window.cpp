// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Elo window. A voice call or file transfer keeps the process alive
// when all windows are closed. Quitting the tray ends both.
#include "elo.h"
#include "audio.h"
#include "capture.h"
#include <QtEndian>
#include <QtWidgets>
#include <cerrno>
#include <csignal>
#include <deque>
#include <functional>
#ifdef Q_OS_WIN
#include <winsock2.h>
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "win/link.h"
#include "win/names.h"
#include "win/download.h"
#undef small
#undef near
#undef far
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <sys/time.h>
#endif

static bool pt;
static QString T(const char *en, const char *por) { return QString::fromUtf8(pt ? por : en); }

// The look: soft dark surfaces and light text, no strong colour anywhere. The
// one thing that calls for attention is the light button of each screen.
namespace look {
static const QColor back(0x18, 0x19, 0x1c), card(0x21, 0x23, 0x27), over(0x29, 0x2b, 0x30), raised(0x2f, 0x32, 0x38), line(0x2c, 0x2e, 0x34),
    text(0xf0, 0xf0, 0xf2), soft(0xa6, 0xa8, 0xb0), faint(0x74, 0x77, 0x80), trouble(0xe5, 0x9a, 0x9a), online(0x4a, 0xd2, 0x7d), relayed(0xf5, 0xc2, 0x42);
static const char *const sheet = R"(
QPushButton { background: #2f3238; color: #f0f0f2; border: 1px solid transparent; border-radius: 9px; padding: 8px 16px; font-weight: 600; }
QPushButton:hover { background: #383b42; } QPushButton:pressed { background: #292b30; } QPushButton:focus { border-color: #747780; }
QPushButton:disabled { background: #25272b; color: #6a6d75; }
QPushButton[main="true"] { background: #ececef; color: #18191c; }
QPushButton[main="true"]:hover { background: #ffffff; } QPushButton[main="true"]:pressed { background: #cfd0d5; }
QPushButton[main="true"]:disabled { background: #33363c; color: #7d8088; }
QPushButton[small="true"] { padding: 4px 12px; border-radius: 7px; }
QLineEdit, QListWidget { background: #131416; color: #f0f0f2; border: 1px solid #2f3238; border-radius: 9px; padding: 8px 10px; selection-background-color: #4a4e57; }
QLineEdit:focus, QListWidget:focus { border-color: #747780; }
QListWidget { padding: 4px; outline: 0; } QListWidget::item { padding: 6px 8px; border-radius: 6px; } QListWidget::item:selected { background: #33363c; color: #f0f0f2; }
#pick { background: #131416; border: 1px solid #2f3238; border-radius: 9px; }
QPushButton[pick="true"] { background: transparent; color: #a6a8b0; border-radius: 7px; padding: 6px 4px; }
QPushButton[pick="true"]:hover { color: #f0f0f2; } QPushButton[pick="true"]:checked { background: #3a3d45; color: #f0f0f2; }
QPushButton[pick="true"]:disabled { color: #5b5e66; } QPushButton[pick="true"]:checked:disabled { background: #25272b; color: #6a6d75; }
QTextEdit#said { background: transparent; border: 0; }
QPlainTextEdit#pen { color: #f0f0f2; padding: 5px 6px; } QPlainTextEdit#pen:focus { border-color: #747780; } QPlainTextEdit#pen:disabled { background: #1c1d21; }
QToolButton { background: transparent; border: 0; border-radius: 7px; } QToolButton:hover { background: #3a3d45; }
QPlainTextEdit { background: #131416; color: #a6a8b0; border: 1px solid #2f3238; border-radius: 9px; padding: 6px 8px; }
QProgressBar { background: #131416; border: 0; border-radius: 3px; max-height: 6px; } QProgressBar::chunk { background: #ececef; border-radius: 3px; }
QTabWidget::pane { border: 0; border-top: 1px solid #2c2e34; } QTabWidget::tab-bar { left: 10px; }
QTabBar { background: transparent; } QTabBar::tab { background: transparent; color: #a6a8b0; border: 0; border-bottom: 2px solid transparent; border-top-left-radius: 7px; border-top-right-radius: 7px; padding: 11px 10px 9px 10px; margin-right: 6px; font-weight: 600; }
QTabBar::tab:hover { color: #f0f0f2; } QTabBar::tab:selected { color: #f0f0f2; border-bottom-color: #ececef; } QTabBar::tab:selected:focus { background: #25272b; }
QScrollArea, QTreeWidget { background: transparent; border: 0; outline: 0; }
QScrollBar:vertical { background: transparent; width: 9px; margin: 2px; } QScrollBar::handle:vertical { background: #3a3d45; border-radius: 2px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: #565a64; } QScrollBar::add-line, QScrollBar::sub-line { height: 0; } QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QComboBox { background: #131416; color: #f0f0f2; border: 1px solid #2f3238; border-radius: 9px; padding: 7px 10px; } QComboBox:hover { border-color: #4a4e57; } QComboBox:focus { border-color: #747780; }
QComboBox::drop-down { border: 0; width: 28px; } QComboBox QAbstractItemView { background: #292b30; color: #f0f0f2; border: 1px solid #3a3d45; selection-background-color: #3a3d45; selection-color: #f0f0f2; outline: 0; padding: 4px; }
QMenu { background: #292b30; color: #f0f0f2; border: 1px solid #3a3d45; border-radius: 10px; padding: 5px; }
QMenu::item { padding: 7px 18px 7px 12px; border-radius: 6px; } QMenu::item:selected { background: #3a3d45; } QMenu::item:disabled { color: #747780; background: transparent; } QMenu::separator { height: 1px; background: #3a3d45; margin: 5px 8px; }
QToolTip { background: #292b30; color: #f0f0f2; border: 1px solid #3a3d45; padding: 5px; }
)";
#ifdef Q_OS_WIN
// the title bar of every window in the colour of what is below it; Windows 10
// only knows light and dark
class Caption : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *o, QEvent *e) override
    {
        auto *w = e->type() == QEvent::Show && o->isWidgetType() ? static_cast<QWidget *>(o) : nullptr;
        if (w && w->isWindow() && (w->windowType() == Qt::Window || w->windowType() == Qt::Dialog)) {
            COLORREF c = RGB(back.red(), back.green(), back.blue());
            DwmSetWindowAttribute(reinterpret_cast<HWND>(w->winId()), 35 /* DWMWA_CAPTION_COLOR */, &c, sizeof c);
        }
        return false;
    }
};
#endif
static void dress(QApplication &a)
{
#ifdef Q_OS_WIN
    a.styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    a.installEventFilter(new Caption(&a));
#endif
    a.setStyle("Fusion");
    QPalette p(raised, back);
    for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText, QPalette::BrightText}) p.setColor(r, text), p.setColor(QPalette::Disabled, r, faint);
    p.setColor(QPalette::Base, QColor(0x13, 0x14, 0x16)), p.setColor(QPalette::AlternateBase, card), p.setColor(QPalette::ToolTipBase, over);
    p.setColor(QPalette::Highlight, QColor(0x4a, 0x4e, 0x57)), p.setColor(QPalette::HighlightedText, text), p.setColor(QPalette::PlaceholderText, faint);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    p.setColor(QPalette::Accent, soft);
#endif
    p.setColor(QPalette::Link, text);
    a.setPalette(p), a.setStyleSheet(sheet);
}
}
static void tint(QWidget *w, const QColor &c)
{
    QPalette q = w->palette();
    q.setColor(QPalette::WindowText, c), w->setPalette(q);
}
static QFont sized(QFont f, double k, bool bold = false)
{
    f.setPointSizeF(f.pointSizeF() * k), f.setBold(bold);
    return f;
}
static QLabel *label(const QString &t, const QColor &c = look::text, double k = 1, bool bold = false)
{
    auto *l = new QLabel(t);
    l->setTextFormat(Qt::PlainText), l->setWordWrap(true), l->setFont(sized(l->font(), k, bold)), tint(l, c);
    return l;
}
static QPushButton *button(const QString &t, bool main = false, bool small = false)
{
    auto *b = new QPushButton(t);
    b->setProperty("main", main), b->setProperty("small", small), b->setAutoDefault(false), b->setCursor(Qt::PointingHandCursor);
    if (!small) b->setMinimumHeight(38);
    return b;
}

// ---------------------------------------------------------------- service
class Service : public QObject {
    Q_OBJECT
public:
    QJsonObject now;
    bool alive = false;
    QString made; // the last invitation or confirmation
    QImage photo(const QJsonObject &o) const { return images.value(o["photo"].toString()); }
    explicit Service(QObject *p) : QObject(p)
    {
        retry.setInterval(1500);
        connect(&retry, &QTimer::timeout, this, &Service::open);
        open();
    }
    void send(const QString &line, std::function<void(QString)> done = {})
    {
        QByteArray b = QString(line).replace('\n', ' ').toUtf8() + '\n';
        if (!put(b)) {
            if (done) done("service");
            return;
        }
        waiting.push_back(done);
    }
    void speech(const QByteArray &tag, const QByteArray &frame) { put("audio " + tag + " " + frame.toHex() + "\n"); }
    void group_speech(const QByteArray &frame) { put("gaudio " + frame.toHex() + "\n"); }
signals:
    void phone(const QByteArray &line);
    void sound(const QByteArray &tag, const QByteArray &data);
    void changed();
    void photoReady();
    void pong(int seq, double ms);
    void chat(const QJsonObject &o);       // a message or a file, new or changed
    void wanted(const QString &peer);      // the person clicked the notice of a message
    void group(const QJsonObject &o);      // a message to a whole network
    void group_sound(const QString &peer, const QByteArray &data);
    void group_watch(const QString &peer, quint16 port, const QByteArray &token); // wants to see my screen
    void group_want(const QString &peer, const QString &net, const QString &key, quint16 port, const QByteArray &token); // a file that I offered
    void group_end(const QString &what, const QString &why);
    void group_joined(const QString &net, const QString &peer); // came into the call that I am in
    void look(); // time to ask the sites for the newest version
    void plug(const QString &tag, const QString &peer, bool has, bool first); // plug.h: the same plugin is on there too, or no longer
    void door(const QString &tag, const QString &peer, quint16 port, const QByteArray &token);
private:
    QByteArray in;
    QTimer retry;
    std::deque<std::function<void(QString)>> waiting;
    // Status only carries ids. Ask for new images one at a time, even when
    // opening a window in a network with hundreds of friends.
    QHash<QString, QImage> images;
    QStringList todo;
    QString fetching;
    void fetch()
    {
        if (!fetching.isEmpty() || todo.isEmpty()) return;
        QString id = todo.takeFirst();
        fetching = id;
        send("photo get " + id, [this, id](const QString &line) {
            fetching.clear();
            if (line.size() == PHOTO_BYTES * 2 && images.contains(id)) {
                QByteArray rgb = QByteArray::fromHex(line.toLatin1());
                if (rgb.size() == PHOTO_BYTES) {
                    images[id] = QImage(reinterpret_cast<const uchar *>(rgb.constData()), PHOTO_SIDE, PHOTO_SIDE, QImage::Format_RGB888).copy();
                    emit photoReady();
                }
            }
            QTimer::singleShot(0, this, &Service::fetch);
        });
    }
    void photos()
    {
        QHash<QString, QImage> keep;
        todo.clear();
        auto add = [&](const QJsonObject &o) {
            QString id = o["photo"].toString();
            if (id.size() != 32 || keep.contains(id)) return;
            keep[id] = images.value(id);
            if (keep[id].isNull() && fetching != id) todo << id;
        };
        add(now);
        for (const auto &v : now["peers"].toArray()) add(v.toObject());
        for (const auto &n : now["nets"].toArray()) for (const auto &v : n.toObject()["asks"].toArray()) add(v.toObject());
        images.swap(keep);
        fetch();
    }
#ifdef Q_OS_WIN
    HANDLE pipe = INVALID_HANDLE_VALUE;
    OVERLAPPED get{};
    QWinEventNotifier *note = nullptr;
    char buf[16384];
    int tries = 0;
public:
    ~Service() override
    {
        DWORD n;
        if (pipe != INVALID_HANDLE_VALUE) CancelIoEx(pipe, &get), GetOverlappedResult(pipe, &get, &n, TRUE), CloseHandle(pipe);
    }
private:
    bool put(const QByteArray &b)
    {
        if (pipe == INVALID_HANDLE_VALUE) return false;
        OVERLAPPED o{};
        DWORD n = 0;
        o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool ok = WriteFile(pipe, b.constData(), DWORD(b.size()), nullptr, &o) || GetLastError() == ERROR_IO_PENDING;
        if (ok && WaitForSingleObject(o.hEvent, 2000)) CancelIoEx(pipe, &o);
        ok = ok && GetOverlappedResult(pipe, &o, &n, TRUE) && n == DWORD(b.size());
        CloseHandle(o.hEvent);
        return ok;
    }
    void open()
    {
        QString p = qEnvironmentVariable("ELO_SOCK", QString::fromWCharArray(ELO_PIPE));
        pipe = elo_link(reinterpret_cast<const wchar_t *>(p.utf16()));
        if (pipe == INVALID_HANDLE_VALUE) { // the service starts when somebody asks, and that takes a moment
            if (GetLastError() == ERROR_FILE_NOT_FOUND && tries % 20 == 0) elo_start();
            retry.start(++tries < 40 ? 200 : 2000);
            if (tries == 1 || tries == 40) emit changed();
            return;
        }
        retry.stop(), tries = 0;
        if (!get.hEvent) {
            get.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            note = new QWinEventNotifier(get.hEvent, this);
            connect(note, &QWinEventNotifier::activated, this, &Service::read);
        }
        put("watch\n"), next();
    }
    void next()
    {
        ResetEvent(get.hEvent), get.Offset = get.OffsetHigh = 0;
        if (!ReadFile(pipe, buf, sizeof buf, nullptr, &get) && GetLastError() != ERROR_IO_PENDING) lost();
    }
    void read()
    {
        DWORD n = 0;
        if (pipe == INVALID_HANDLE_VALUE) { ResetEvent(get.hEvent); return; }
        if (!GetOverlappedResult(pipe, &get, &n, FALSE)) {
            if (GetLastError() != ERROR_IO_INCOMPLETE) lost();
            return;
        }
        ResetEvent(get.hEvent), hear(QByteArray(buf, n));
        if (pipe != INVALID_HANDLE_VALUE) next();
    }
    void lost()
    {
        ResetEvent(get.hEvent);
        if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
        pipe = INVALID_HANDLE_VALUE, over();
    }
#else
    int fd = -1;
    QSocketNotifier *note = nullptr;
    bool put(const QByteArray &b) { return fd >= 0 && ::send(fd, b.constData(), size_t(b.size()), MSG_NOSIGNAL) == b.size(); }
    void open()
    {
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        QByteArray p = qgetenv("ELO_SOCK");
        if (p.isEmpty()) p = "/run/elo/elo.sock";
        qstrncpy(a.sun_path, p.constData(), sizeof a.sun_path);
        fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (::connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) < 0) {
            ::close(fd), fd = -1;
            retry.start();
            emit changed();
            return;
        }
        retry.stop();
        note = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(note, &QSocketNotifier::activated, this, &Service::read);
        ::send(fd, "watch\n", 6, MSG_NOSIGNAL);
    }
    void read()
    {
        char b[16384];
        ssize_t n = ::recv(fd, b, sizeof b, MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) {
            note->setEnabled(false), note->deleteLater(), note = nullptr;
            ::close(fd), fd = -1, over();
            return;
        }
        hear(QByteArray(b, n));
    }
#endif
    void over() // the service went away
    {
        alive = false, now = {};
        in.clear(), waiting.clear(), images.clear(), todo.clear(), fetching.clear();
        retry.start();
        emit changed();
    }
    void hear(const QByteArray &b)
    {
        in.append(b);
        bool news = false;
        for (qsizetype e; (e = in.indexOf('\n')) >= 0; in.remove(0, e + 1)) {
            QByteArray l = in.left(e);
            if (l.startsWith('{')) now = QJsonDocument::fromJson(l).object(), alive = true, news = true;
            else if (l.startsWith("chat {")) emit chat(QJsonDocument::fromJson(l.mid(5)).object());
            else if (l.startsWith("voice ")) emit phone(l);
            else if (l.startsWith("audio ") && l.size() > 31 && l[22] == ' ') emit sound(l.mid(6, 16), QByteArray::fromHex(l.mid(23)));
            else if (l.startsWith("gaudio ") && l.size() > 16) emit group_sound(QString::fromLatin1(l.mid(7, 8)), QByteArray::fromHex(l.mid(16)));
            else if (l.startsWith("group {")) emit group(QJsonDocument::fromJson(l.mid(6)).object());
            else if (l.startsWith("gwatch ")) { auto w = l.split(' '); if (w.size() == 4) emit group_watch(QString::fromLatin1(w[1]), quint16(w[2].toInt()), QByteArray::fromHex(w[3])); }
            else if (l.startsWith("gwant ")) { auto w = l.split(' '); if (w.size() == 6) emit group_want(QString::fromLatin1(w[1]), QString::fromLatin1(w[2]), QString::fromLatin1(w[3]), quint16(w[4].toInt()), QByteArray::fromHex(w[5])); }
            else if (l.startsWith("gend ")) { auto w = l.split(' '); if (w.size() == 3) emit group_end(QString::fromLatin1(w[1]), QString::fromLatin1(w[2])); }
            else if (l.startsWith("joined ")) { auto w = l.split(' '); if (w.size() == 3) emit group_joined(QString::fromLatin1(w[1]), QString::fromLatin1(w[2])); }
            else if (l.startsWith("plug ")) { auto w = l.split(' '); if (w.size() == 5) emit plug(QString::fromLatin1(w[1]), QString::fromLatin1(w[2]), w[3] == "1", w[4] == "1"); }
            else if (l.startsWith("door ")) { auto w = l.split(' '); if (w.size() == 5) emit door(QString::fromLatin1(w[1]), QString::fromLatin1(w[2]), quint16(w[3].toInt()), QByteArray::fromHex(w[4])); }
            else if (l.startsWith("open ")) emit wanted(QString::fromUtf8(l.mid(5)));
            else if (l == "look") emit look();
            else if (l.startsWith("pong ")) emit pong(l.split(' ').value(1).toInt(), l.split(' ').value(2).toDouble() / 1000);
            else if (!waiting.empty()) {
                if (l.startsWith("elo-")) made = QString::fromLatin1(l), l = "ok"; // an invitation or confirmation
                auto f = waiting.front();
                waiting.pop_front();
                if (f) f(l == "ok" ? QString() : QString::fromUtf8(l.mid(4)));
            }
        }
        if (news) photos(), emit changed();
    }
};

static QString problem(const QString &e)
{
    if (e == "code") return T("This is not a complete Elo code. Copy it again, from “elo-” to the end.", "Isso não é um código completo do Elo. Copie de novo, de “elo-” até o fim.");
    if (e == "no_bridge") return T("No friend in this network is online and able to help yet.", "Ainda não há nenhum amigo online nessa rede que possa servir de ponte.");
    if (e == "expired") return T("The confirmation expired. Ask for a new one.", "A confirmação venceu. Peça uma nova.");
    if (e == "wrong_confirm") return T("This confirmation does not match a pending request on this PC.", "Esta confirmação não corresponde a um pedido pendente neste PC.");
    if (e == "own") return T("This is your own invitation. Send it to your friend.", "Este é o seu próprio convite. Mande para o amigo.");
    if (e == "own_code") return T("This is your own code. Paste the one of your friend.", "Este é o seu próprio código. Cole o do seu amigo.");
    if (e == "is_code") return T("This is the code of somebody who wants an invitation. It goes in Invite friends.", "Este é o código de quem quer um convite. Ele vai em Convidar amigos.");
    if (e == "not_code") return T("This is not the code of your friend. In the Elo of your friend, press Join and copy the code that appears.", "Este não é o código do seu amigo. No Elo dele, clique em Entrar e copie o código que aparece.");
    if (e == "other_code") return T("This invitation was made for another code. The code changes each time Elo opens: send the one above again and ask for a new invitation.", "Este convite foi feito para outro código. O código muda toda vez que o Elo abre: mande de novo o que está acima e peça outro convite.");
    if (e == "starting") return T("Elo is still getting ready. Try again in a moment.", "O Elo ainda está se preparando. Tente de novo em instantes.");
    if (e == "own_reply") return T("This is your own reply. Send it to whoever invited you.", "Esta é a sua própria resposta. Mande para quem convidou você.");
    if (e == "old") return T("This reply is for an invitation that is no longer valid. Send a new one.", "Esta resposta é de um convite que não vale mais. Mande um novo.");
    if (e == "old_code") return T("This code is of an old Elo. Your friend has to update Elo and send a new code.", "Este código é de um Elo antigo. Seu amigo precisa atualizar o Elo e mandar outro código.");
    if (e == "other_elo") return T("This code is of another Elo. You both need the newest official one, from ", "Este código é de outro Elo. Vocês dois precisam do oficial mais novo, de ") + "github.com/Kxinha/Elo-VPN";
    if (e == "update") return T("A new version of Elo is out. Update it to connect.", "Saiu uma versão nova do Elo. Atualize para se conectar.");
    if (e == "other") return T("This reply is for a network of somebody else.", "Esta resposta é da rede de outra pessoa.");
    if (e == "already") return T("You are already in this network.", "Você já está nesta rede.");
    if (e == "clash") return T("By rare chance two PCs got the same address. One of them has to reinstall Elo.", "Por um acaso raro, dois PCs ficaram com o mesmo endereço. Um deles precisa reinstalar o Elo.");
    if (e == "full") return T("There is no more room.", "Não cabe mais.");
    if (e == "name") return T("Write a name.", "Escreva um nome.");
    if (e == "port") return T("Write ports from 1 to 65535. A range is like 7777-7780.", "Escreva portas de 1 a 65535. Um intervalo é assim: 7777-7780.");
    if (e == "firewall") return T("The system firewall refused the change.", "O firewall do sistema recusou a mudança.");
    if (e == "no_voice") return T("Voice calls need Elo 0.9.0 on both PCs.", "Chamadas precisam do Elo 0.9.0 nos dois PCs.");
    if (e == "no_screen") return T("Screen sharing needs Elo 0.10.0 on both PCs.", "Compartilhar a tela precisa do Elo 0.10.0 nos dois PCs.");
    if (e == "no_remote") return T("Remote access needs Elo 0.25.0 on both PCs.", "O acesso remoto precisa do Elo 0.25.0 nos dois PCs.");
    if (e == "nobody") return T("Nobody else is online with Elo 0.12.0 or later.", "Ninguém mais está online com o Elo 0.12.0 ou mais novo.");
    if (e == "busy") return T("You are already in a call or sharing.", "Você já está em uma chamada ou compartilhando.");
    if (e == "off") return T("You are disconnected", "Você está desconectado");
    if (e == "no_chat") return T("Your friend needs Elo 0.6.0 for this.", "Para isso, seu amigo precisa do Elo 0.6.0.");
    if (e == "gone") return T("This is no longer offered.", "Isto não está mais disponível.");
    if (e == "not_up") return T("This friend is not connected now.", "Este amigo não está conectado agora.");
    if (e == "service") return T("The Elo service is not running.", "O serviço do Elo não está rodando.");
    return T("It did not work: ", "Não deu certo: ") + e;
}
static QString why(const QString &h, const QJsonObject &me)
{
    if (h == "old_elo") return T("Has an old or changed Elo", "Está com um Elo antigo ou modificado");
    if (h == "new_elo") return T("Has a newer Elo than yours", "Está com um Elo mais novo que o seu");
    if (h == "other_elo") return me["official"].toBool() ? T("Has an Elo that is not official", "Está com um Elo não oficial") : T("Your Elo is not official", "O seu Elo não é oficial");
    if (h == "connecting" || h == "starting") return T("Connecting…", "Conectando…");
    if (h == "off") return T("You are disconnected", "Você está desconectado");
    if (h == "left") return T("Offline", "Offline");
    if (h == "offline") return T("You have no Internet", "Você está sem internet");
    if (h == "blocked") return T("UDP is blocked, trying TCP", "UDP bloqueado, tentando TCP");
    if (h == "both_hard") return T("Both networks block direct connections", "As duas redes barram conexão direta");
    if (h == "no_way") return T("Could not connect", "Não deu para conectar");
    return T("Offline", "Offline");
}

// how a connected friend is reached, in a word or two
static QString way(const QJsonObject &p)
{
    QString v = p["via"].toString();
    return v == "bridge" ? T("Internet of ", "internet de ") + p["bridge"].toString() : v == "LAN" ? T("local network", "rede local") : v == "router" ? T("local network, through the router", "rede local, pelo roteador") : v;
}
static QString ask_help() { return T("The last way is a friend connected to both who lends the Internet: Settings, P2P, Use my connection as a relay.", "A última saída é um amigo conectado aos dois emprestar a internet: Configurações, P2P, Usar minha conexão como relay."); }

// The friend is there, but not with the same Elo: then there is no connection at all.
static bool apart(const QJsonObject &p) { return !p["up"].toBool() && p["hint"].toString().endsWith("_elo"); }
// Why there is no direct way to this friend, in a line, and only as much as the
// service knows. Nothing for who is offline: nobody heard of that PC.
static QString reason(const QJsonObject &me, const QJsonObject &p)
{
    bool up = p["up"].toBool(), relay = up && p["via"] == "bridge", lost = !up && p["hint"] == "no_way";
    if (apart(p)) return p["hint"] == "old_elo" ? T("The Elo there is old, or somebody changed it. That PC needs the newest official one.", "O Elo de lá é antigo, ou alguém o modificou. Aquele PC precisa do oficial mais novo.")
                       : p["hint"] == "new_elo" ? T("The Elo there is newer. This PC needs the update too.", "O Elo de lá é mais novo. Este PC também precisa da atualização.")
                       : me["official"].toBool() ? T("The Elo there is not the one of the project. That PC needs the official one.", "O Elo de lá não é o do projeto. Aquele PC precisa do oficial.")
                                                 : T("The Elo of this PC is not a package of the project, and only connects to others like it.", "O Elo deste PC não é um pacote do projeto, e só se conecta com outros iguais a ele.");
    if (!up && p["hint"] == "both_hard") return T("Both routers change ports for every connection and there is no IPv6 on both sides.", "Os dois roteadores trocam a porta a cada conexão e não há IPv6 dos dois lados.");
    if (!relay && !lost) return {};
    if (p["answered"].toBool()) return T("A port answered, but no direct connection held.", "Uma porta respondeu, mas nenhuma conexão direta se manteve.");
    if (lost) return T("Elo is open on the other PC, but no port answered between you two.", "O Elo está aberto no outro PC, mas nenhuma porta respondeu entre vocês.");
    return T("No direct method worked.", "Nenhum método direto funcionou.") + (p.contains("tried") ? T(" No port answered between you two.", " Nenhuma porta respondeu entre vocês.") : QString());
}
// What was tried, and what opens a direct way. The relay is the last line: it
// needs a friend who lends the Internet, and hardly anybody has one.
static QString no_direct(const QJsonObject &me, const QJsonObject &p)
{
    if (reason(me, p).isEmpty()) return {};
    if (apart(p)) return "<table width='350'><tr><td>" + reason(me, p) + "<br><br>" + T("All friends need the same official version. It is on ", "Todos os amigos precisam da mesma versão oficial. Ela está em ") + "github.com/Kxinha/Elo-VPN<br><br>" +
        T("An old or changed Elo could do anything on your network, so it does not get in. Networks, friends and addresses stay when it is replaced.", "Um Elo antigo ou modificado poderia fazer qualquer coisa na sua rede, então ele não entra. Redes, amigos e endereços continuam quando ele é trocado.") + "</td></tr></table>";
    static const struct { const char *id, *en, *por; } all[] = {{"lan", "the local network", "a rede local"}, {"router", "the router at home", "o roteador de casa"}, {"ipv6", "IPv6", "IPv6"}, {"ipv6-500", "IPv6 on port 500", "IPv6 pela porta 500"},
        {"punch", "UDP hole punching", "UDP hole punching"}, {"mapped", "the port opened by the router", "a porta aberta pelo roteador"}, {"predict", "port prediction", "previsão de porta"}, {"ports", "256 UDP ports at once", "256 portas UDP de uma vez"}, {"tcp", "TCP", "TCP"}};
    const QJsonArray tried = p["tried"].toArray();
    QStringList names, l;
    for (const auto &x : tried) for (const auto &w : all) if (x.toString() == w.id) names << T(w.en, w.por);
    if (!names.isEmpty()) {
        QString last = names.takeLast();
        l << T("Elo tried ", "O Elo tentou ") + (names.isEmpty() ? last : names.join(", ") + T(" and ", " e ") + last) + ". " + (p["answered"].toBool() ? T("A port answered, but the connection did not hold.", "Uma porta respondeu, mas a conexão não se manteve.") : T("No port answered.", "Nenhuma porta respondeu.")) << QString();
    }
    l << "<b>" + T("What opens a direct way", "O que abre um caminho direto") + "</b>";
    bool six = me["v6"].toBool(), his = p["net6"].toBool(), open = me["router"].toObject()["door"] == "open" || tried.contains("mapped");
    if (me.contains("udp") && !me["udp"].toBool()) l << T("• Your network blocks UDP, and nearly every direct method needs it. Allow it there, or use another network.", "• Sua rede bloqueia UDP, e quase todo método direto precisa dele. Libere nela ou use outra rede.");
    else if (p["nat"] == "noudp") l << T("• The network of your friend blocks UDP, and nearly every direct method needs it. It has to be allowed there, or the PC has to use another network.", "• A rede do seu amigo bloqueia UDP, e quase todo método direto precisa dele. É preciso liberar nela ou usar outra rede.");
    else {
        // the same public address: one house, or two behind the same CGNAT
        if (tried.contains("lan")) l << T("• If both PCs are in the same house, turn off client isolation in the Wi-Fi, or take the one on the guest network out of it.", "• Se os dois PCs estão na mesma casa, desligue o isolamento de clientes do Wi-Fi ou tire da rede de convidados o que estiver nela.");
        if (!six || !his) l << T("• IPv6 turned on in both routers. ", "• IPv6 ligado nos dois roteadores. ") + (his ? T("Only your side does not have it.", "Só falta no seu lado.") : six ? T("Only your friend does not have it.", "Só falta no lado do seu amigo.") : T("Neither side has it.", "Nenhum dos lados tem."));
        if (!open) l << (six && his ? T("• The port of Elo open in one of the routers", "• A porta do Elo aberta em um dos roteadores") : T("• Or the port of Elo open in one of the routers", "• Ou a porta do Elo aberta em um dos roteadores")) + T(", by UPnP or by hand. Yours is UDP %1. Behind CGNAT, ask the provider for a public IP address first.", ", por UPnP ou na mão. A sua é a UDP %1. Atrás de CGNAT, antes é preciso pedir um IP público ao provedor.").arg(me["port"].toInt());
        if (six && his && open) l << T("• You both have IPv6 and a router already opened the port, so a firewall or the provider is blocking it on one side.", "• Vocês dois têm IPv6 e um roteador já abriu a porta, então um firewall ou o provedor está barrando em um dos lados.");
    }
    l << QString();
    if (p["up"].toBool()) l << T("Elo keeps trying, and changes to a direct connection by itself.", "O Elo continua tentando e troca para a conexão direta sozinho.");
    else l << ask_help() << QString() << T("Elo keeps trying.", "O Elo continua tentando.");
    return "<table width='350'><tr><td>" + l.join("<br>") + "</td></tr></table>";
}

static QString called(const QJsonObject &p);
// What the line Internet of a friend means: the two PCs side by side, what comes
// of it between them, and every term. Only what each service measured.
static QString net_help(const QJsonObject &me, const QJsonObject &p)
{
    const QString nat = p["nat"].toString(), mine = !me["ready"].toBool() ? QString() : me["udp"].toBool() ? me["nat"].toString() : QString("noudp"), via = p["via"].toString();
    if (nat.isEmpty()) return {};
    bool up = p["up"].toBool(), six = me["v6"].toBool(), his = p["net6"].toBool();
    auto kind = [](const QString &n) { return n.isEmpty() ? T("checking", "verificando") : n == "noudp" ? T("UDP blocked", "UDP bloqueado") : n == "hard" ? T("hard NAT", "NAT difícil") : n == "none" ? T("public IPv4", "IPv4 público") : T("easy NAT", "NAT fácil"); };
    auto have = [](bool b) { return b ? T("has it", "tem") : T("does not have it", "não tem"); };
    auto line = [](const QString &a, const QString &b, const QString &c) { return "<tr><td>" + a + "</td><td style='padding-left:14px'>" + b + "</td><td style='padding-left:14px'>" + c + "</td></tr>"; };
    QString between;
    if (up && (via == "LAN" || via == "router")) between = T("You are on the same local network, so the connection does not depend on any of this.", "Vocês estão na mesma rede local, então a conexão não depende de nada disso.");
    else if (mine.isEmpty()) between = T("Elo is still checking your network.", "O Elo ainda está verificando a sua rede.");
    else {
        between = six && his ? T("You both have IPv6, so Elo tries it first, without NAT. ", "Vocês dois têm IPv6, então o Elo tenta por ele primeiro, sem NAT. ")
                : six ? T("Your friend does not have IPv6, so only IPv4 is left. ", "Seu amigo não tem IPv6, então resta o IPv4. ")
                : his ? T("You do not have IPv6, so only IPv4 is left. ", "Você não tem IPv6, então resta o IPv4. ")
                      : T("Neither of you has IPv6, so only IPv4 is left. ", "Nenhum de vocês tem IPv6, então resta o IPv4. ");
        between += mine == "noudp" || nat == "noudp" ? T("With UDP blocked on one side, Elo has to use TCP, which connects less often.", "Com UDP bloqueado em um dos lados, o Elo precisa usar TCP, que conecta com menos frequência.")
                 : mine == "hard" && nat == "hard" ? T("On IPv4 both of you have a hard NAT, the worst case: neither side knows which port to call. A port opened in one of the routers helps.", "No IPv4 os dois têm NAT difícil, o pior caso: nenhum lado sabe qual porta chamar. Uma porta aberta em um dos roteadores ajuda.")
                 : mine == "hard" || nat == "hard" ? T("On IPv4 one side has a hard NAT, so Elo may need to try many ports, for about 30 seconds.", "No IPv4 um dos lados tem NAT difícil, então o Elo pode precisar testar muitas portas, por uns 30 segundos.")
                                                  : T("On IPv4 neither side has a hard NAT, so a direct connection usually works.", "No IPv4 nenhum dos lados tem NAT difícil, então a conexão direta costuma funcionar.");
    }
    QStringList l;
    l << "<b>" + T("Between you two", "Entre vocês") + "</b>" << between;
    if (!up) l << T("The data of your friend is the last that Elo received.", "Os dados do seu amigo são os últimos que o Elo recebeu.");
    l << QString() << "<b>" + T("What each term means", "O que cada termo quer dizer") + "</b>";
    l << T("<b>IPv6</b>: the PC has its own address on the Internet, without NAT.", "<b>IPv6</b>: o PC tem um endereço próprio na internet, sem NAT.");
    l << T("<b>No IPv6</b>: the PC has no IPv6 address of the Internet. Usually the provider does not offer it, or it is off in the router or in the PC. The one that begins with fd66 only exists inside Elo.",
           "<b>Sem IPv6</b>: o PC não tem endereço IPv6 da internet. Em geral o provedor não oferece, ou está desligado no roteador ou no PC. O que começa com fd66 só existe dentro do Elo.");
    l << T("<b>NAT</b>: the router, or the provider, puts many devices behind one IPv4 address and changes the ports on the way out.", "<b>NAT</b>: o roteador, ou o provedor, põe vários aparelhos atrás de um só IPv4 e troca as portas na saída.");
    l << T("<b>Easy NAT</b>: two servers on the Internet saw the PC on the same port, so a friend knows which one to call. It also appears without NAT, or when only one server answered.",
           "<b>NAT fácil</b>: dois servidores da internet viram o PC na mesma porta, então o amigo sabe qual chamar. Também aparece sem NAT, ou quando só um servidor respondeu.");
    l << T("<b>Hard NAT</b>: each server saw a different port, so the one for your friend has to be guessed. Common on mobile Internet, CGNAT and company networks.",
           "<b>NAT difícil</b>: cada servidor viu uma porta diferente, então a do amigo precisa ser adivinhada. Comum em internet móvel, CGNAT e redes de empresa.");
    l << T("<b>UDP blocked</b>: no server answered over UDP, which nearly every direct method uses.", "<b>UDP bloqueado</b>: nenhum servidor respondeu por UDP, que quase todo método direto usa.");
    return "<table width='420'><tr><td><table cellspacing='0'>" + line("", "<b>" + T("You", "Você") + "</b>", "<b>" + called(p).toHtmlEscaped() + "</b>")
         + line("IPv6", have(six), have(his)) + line("IPv4", kind(mine), kind(nat)) + "</table><br><br>" + l.join("<br>") + "</td></tr></table>";
}

// ---------------------------------------------------------------- widgets
#include "photo_ui.h"

// Small drawn buttons, the same on every desktop.
class Glyph : public QAbstractButton {
public:
    enum What { Copy, Tune, Plus, Close, Done, Face, Clip, Send, Phone, Mic, Speaker, Screen, Full, Grid, One, Chat, Why, Play, Pause, Remote, Mouse, Keyboard, Pad } what;
    int news = 0; // of the chat, while it is out of sight
    Glyph(What w, const QString &tip, QWidget *p = nullptr) : QAbstractButton(p), what(w)
    {
        setFixedSize(30, 30), setToolTip(tip), setAccessibleName(tip), setCursor(Qt::PointingHandCursor);
    }
    static void handset(QPainter &g)
    {
        QPainterPath p;
        p.moveTo(-7, -8), p.lineTo(-3, -8), p.lineTo(-1.5, -3.5), p.lineTo(-4, -1.5);
        p.quadTo(-2, 2, 1.5, 4), p.lineTo(3.5, 1.5), p.lineTo(8, 3), p.lineTo(8, 7);
        p.cubicTo(7, 11, -11, -1, -7, -8);
        g.drawPath(p);
    }
    static void monitor(QPainter &g)
    {
        g.drawRoundedRect(QRectF(-8, -7, 16, 11), 2, 2), g.drawLine(QPointF(-3.5, 7.5), QPointF(3.5, 7.5)), g.drawLine(QPointF(0, 4), QPointF(0, 7.5));
        g.drawPolyline(QPolygonF{{-2.6, -1.2}, {0, -3.8}, {2.6, -1.2}}), g.drawLine(QPointF(0, -3.6), QPointF(0, 1.4));
    }
    // the screen of somebody with my pointer in it
    static void far_mouse(QPainter &g)
    {
        g.drawPolyline(QPolygonF{{-3.4, 4.2}, {-6, 4.2}, {-8, 2.4}, {-8, -5}, {-6, -7}, {6, -7}, {8, -5}, {8, -1.6}});
        g.save(), g.setBrush(g.pen().color()), g.setPen(QPen(g.pen().color(), 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        g.drawPolygon(QPolygonF{{-.4, -2.4}, {-.4, 7}, {2, 4.8}, {3.5, 8.2}, {5.1, 7.5}, {3.6, 4.2}, {6.6, 4}}), g.restore();
    }
    static void mouse(QPainter &g) { g.drawRoundedRect(QRectF(-5, -8, 10, 16), 5, 5), g.drawLine(QPointF(0, -4.6), QPointF(0, -1.8)); }
    static void keyboard(QPainter &g)
    {
        g.drawRoundedRect(QRectF(-9, -5.5, 18, 11), 2.4, 2.4);
        for (double y : {-2.4, .2}) for (int i = 0; i < 5; i++) g.drawPoint(QPointF(-5.6 + i * 2.8, y));
        g.drawLine(QPointF(-3.2, 2.8), QPointF(3.2, 2.8));
    }
    static void pad(QPainter &g)
    {
        QPainterPath p(QPointF(-5, -5.4));
        p.lineTo(5, -5.4), p.cubicTo(8.4, -5.4, 9.8, 1.6, 9, 4.6), p.cubicTo(8.3, 7, 5.9, 6.3, 4, 3), p.lineTo(-4, 3), p.cubicTo(-5.9, 6.3, -8.3, 7, -9, 4.6), p.cubicTo(-9.8, 1.6, -8.4, -5.4, -5, -5.4);
        g.drawPath(p), g.drawLine(QPointF(-5.4, -1.3), QPointF(-2.4, -1.3)), g.drawLine(QPointF(-3.9, -2.8), QPointF(-3.9, .2));
        g.drawPoint(QPointF(2.7, -.3)), g.drawPoint(QPointF(5, -2.3));
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        if (underMouse() || hasFocus() || ((what == Chat || what == One) && isChecked())) g.setPen(Qt::NoPen), g.setBrush(isDown() ? look::over : look::raised), g.drawRoundedRect(rect(), 8, 8);
        g.translate(width() / 2., height() / 2.);
        g.setBrush(Qt::NoBrush), g.setPen(QPen(!isEnabled() ? look::faint : underMouse() ? look::text : look::soft, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        switch (what) {
        case Phone: handset(g); break;
        case Mic:
            g.drawRoundedRect(QRectF(-3, -8, 6, 10), 3, 3);
            g.drawArc(QRectF(-6, -7, 12, 12), 180 * 16, 180 * 16);
            g.drawLine(QPointF(0, 5), QPointF(0, 8));
            if (isChecked()) g.setPen(QPen(look::trouble, 2)), g.drawLine(-8, -8, 8, 8);
            break;
        case Speaker:
            g.drawPolygon(QPolygonF{{-8,-3},{-5,-3},{0,-7},{0,7},{-5,3},{-8,3}});
            if (isChecked()) {
                g.setPen(QPen(look::trouble, 2)), g.drawLine(4,-2,8,2), g.drawLine(4,2,8,-2);
            } else {
                g.drawArc(QRectF(-3,-5,8,10), -55*16, 110*16);
                g.drawArc(QRectF(-6,-8,14,16), -55*16, 110*16);
            }
            break;
        case Screen: monitor(g); break;
        case Remote: far_mouse(g); break;
        case Mouse:
            mouse(g);
            if (isChecked()) g.setPen(Qt::NoPen), g.setBrush(look::online), g.drawEllipse(QPointF(7, -7), 3, 3);
            break;
        case Keyboard: keyboard(g); break;
        case Pad: pad(g); break;
        case Full:
            for (int i = 0; i < 4; i++) g.drawPolyline(QPolygonF{{-6.5, -2.5}, {-6.5, -6.5}, {-2.5, -6.5}}), g.rotate(90);
            break;
        case Grid:
            for (double x : {-6.5, 1.2}) for (double y : {-6., 1.2}) g.drawRoundedRect(QRectF(x, y, 5.3, 4.8), 1.2, 1.2);
            break;
        case One: // one large, and the others under it, or not
            g.drawRoundedRect(QRectF(-7, -6.5, 14, isChecked() ? 13 : 8), 1.6, 1.6);
            for (int i = 0; i < 3 && !isChecked(); i++) g.drawLine(QPointF(-6.6 + i * 5.2, 5.4), QPointF(-3.8 + i * 5.2, 5.4));
            break;
        case Chat: {
            QPainterPath p, t(QPointF(-4, 3));
            p.addRoundedRect(QRectF(-7, -6.5, 14, 10.5), 3.5, 3.5);
            t.lineTo(-4, 7), t.lineTo(.5, 3), t.closeSubpath(), g.drawPath(p.united(t));
            if (news) g.setPen(QPen(look::back, 2)), g.setBrush(QColor(0xec, 0xec, 0xef)), g.drawEllipse(QPointF(7, -6.5), 4.5, 4.5);
            break;
        }
        case Copy:
            g.drawRoundedRect(QRectF(-2.5, -2.5, 8.5, 8.5), 2, 2);
            g.drawPolyline(QPolygonF{{-4.5, 2.5}, {-6, 2.5}, {-6, -6}, {2.5, -6}, {2.5, -4.5}});
            break;
        case Why: {
            QPainterPath p(QPointF(-2.1, -1.9));
            g.drawEllipse(QPointF(0, 0), 7, 7);
            p.cubicTo(-2.1, -4.7, 2.3, -4.7, 2.3, -1.9), p.cubicTo(2.3, -.3, 0, -.3, 0, 1.4), g.drawPath(p);
            g.setPen(Qt::NoPen), g.setBrush(underMouse() ? look::text : look::soft), g.drawEllipse(QPointF(0, 3.7), .95, .95);
            break;
        }
        case Tune:
            for (int i = 0; i < 2; i++) {
                double y = i ? 3.5 : -3.5, x = i ? -2.5 : 2.5;
                g.drawLine(QPointF(-7, y), QPointF(x - 2.2, y)), g.drawLine(QPointF(x + 2.2, y), QPointF(7, y)), g.drawEllipse(QPointF(x, y), 2.2, 2.2);
            }
            break;
        case Play: g.setBrush(g.pen().color()), g.drawPolygon(QPolygonF{{-3.8, -5.6}, {5.6, 0}, {-3.8, 5.6}}); break;
        case Pause:
            g.setPen(QPen(g.pen().color(), 3.2, Qt::SolidLine, Qt::RoundCap));
            for (double x : {-3.2, 3.2}) g.drawLine(QPointF(x, -4.4), QPointF(x, 4.4));
            break;
        case Plus: g.drawLine(QPointF(-5, 0), QPointF(5, 0)), g.drawLine(QPointF(0, -5), QPointF(0, 5)); break;
        case Close: g.drawLine(QPointF(-4, -4), QPointF(4, 4)), g.drawLine(QPointF(4, -4), QPointF(-4, 4)); break;
        case Done: g.drawPolyline(QPolygonF{{-5, 0}, {-1.5, 3.5}, {5, -4}}); break;
        case Face:
            g.drawEllipse(QPointF(0, 0), 7.5, 7.5), g.drawArc(QRectF(-3.8, -3.6, 7.6, 7.6), 200 * 16, 140 * 16);
            g.drawLine(QPointF(-2.6, -2.4), QPointF(-2.6, -1.6)), g.drawLine(QPointF(2.6, -2.4), QPointF(2.6, -1.6));
            break;
        case Clip: {
            QPainterPath p(QPointF(3.4, -3));
            g.rotate(35);
            p.lineTo(3.4, 4), p.arcTo(QRectF(-3.4, .6, 6.8, 6.8), 0, -180), p.lineTo(-3.4, -5), p.arcTo(QRectF(-3.4, -7.3, 4.6, 4.6), 180, -180), p.lineTo(1.2, 3.6), p.arcTo(QRectF(-1.2, 2.4, 2.4, 2.4), 0, -180), p.lineTo(-1.2, -2);
            g.drawPath(p);
            break;
        }
        case Send: g.drawPolygon(QPolygonF{{-6.5, -6}, {7, 0}, {-6.5, 6}, {-4, 0}}), g.drawLine(QPointF(-4, 0), QPointF(1, 0)); break;
        }
    }
};
// A small question mark: the mouse, a click or the keyboard shows the answer.
class Hint : public Glyph {
public:
    Hint(const QString &name, const QString &text) : Glyph(Why, "")
    {
        setFixedSize(20, 20), setCursor(Qt::WhatsThisCursor), setAccessibleName(name), answer(text);
        connect(this, &QAbstractButton::clicked, this, &Hint::tell);
    }
    void answer(const QString &text)
    {
        if (toolTip() == text) return;
        setToolTip(text), setAccessibleDescription(QTextDocumentFragment::fromHtml(text).toPlainText());
        if (underMouse()) QToolTip::hideText();
    }
    void tell() { QToolTip::showText(mapToGlobal(QPoint(0, height() - 10)), toolTip(), this, rect(), 60000); }
    void enterEvent(QEnterEvent *e) override { Glyph::enterEvent(e), tell(); }
    void leaveEvent(QEvent *e) override { Glyph::leaveEvent(e), QToolTip::hideText(); }
    void focusOutEvent(QFocusEvent *e) override { Glyph::focusOutEvent(e), QToolTip::hideText(); }
};
// An on and off switch that slides.
class Switch : public QAbstractButton {
public:
    qreal at = 0;
    QVariantAnimation move;
    explicit Switch(QWidget *p = nullptr) : QAbstractButton(p)
    {
        setCheckable(true), setFixedSize(46, 26), setCursor(Qt::PointingHandCursor);
        move.setDuration(130);
        connect(&move, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) { at = v.toReal(), update(); });
    }
    void set(bool on)
    {
        if (on == isChecked() && (at == on || move.state() == QAbstractAnimation::Running)) return;
        setChecked(on);
        if (!isVisible()) { move.stop(), at = on, update(); return; }
        move.stop(), move.setStartValue(at), move.setEndValue(qreal(on)), move.start();
    }
    void nextCheckState() override {} // the service says when it changed
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        auto mix = [](const QColor &a, const QColor &b, qreal t) { return QColor(int(a.red() + (b.red() - a.red()) * t), int(a.green() + (b.green() - a.green()) * t), int(a.blue() + (b.blue() - a.blue()) * t)); };
        QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        g.setPen(hasFocus() ? QPen(look::faint, 1.5) : QPen(Qt::NoPen));
        g.setBrush(mix(underMouse() ? QColor(0x42, 0x46, 0x4f) : QColor(0x38, 0x3b, 0x43), QColor(0xec, 0xec, 0xef), at));
        g.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        g.setPen(Qt::NoPen), g.setBrush(mix(look::soft, look::back, at));
        g.drawEllipse(QPointF(13 + at * 20, 13), 8.5, 8.5);
    }
};
// A few choices side by side, all in sight: one click and nothing opens.
class Pick : public QFrame {
public:
    QButtonGroup *g = new QButtonGroup(this);
    explicit Pick(const QStringList &names)
    {
        setObjectName("pick");
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(3, 3, 3, 3), h->setSpacing(2);
        for (const QString &n : names) {
            auto *b = button(n, false, true);
            b->setProperty("pick", true), b->setCheckable(true), b->setFocusPolicy(Qt::TabFocus);
            g->addButton(b, int(g->buttons().size())), h->addWidget(b, 1);
        }
        g->button(0)->setChecked(true);
    }
};
// A list that opens; the arrow says that there is more.
class Choice : public QComboBox {
public:
    Choice() { setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon); }
    void paintEvent(QPaintEvent *e) override
    {
        QComboBox::paintEvent(e);
        QPainter g(this);
        double x = width() - 17, y = height() / 2. - 2;
        g.setRenderHint(QPainter::Antialiasing), g.setPen(QPen(!isEnabled() ? look::faint : underMouse() ? look::text : look::soft, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        g.drawPolyline(QPolygonF{{x - 4, y}, {x, y + 4}, {x + 4, y}});
    }
};
// A rounded surface that holds a part of a dialog.
class Card : public QWidget {
public:
    QVBoxLayout *in = new QVBoxLayout(this);
    Card() { in->setContentsMargins(16, 14, 16, 16), in->setSpacing(8); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.setPen(Qt::NoPen), g.setBrush(look::card), g.drawRoundedRect(rect(), 12, 12);
    }
};

enum { Kind = Qt::UserRole, Data }; // of each line of the list
enum { KNet, KPeer, KAsk, KNote };
// a bell with a line through it: this network gives no notices
static void draw_silence(QPainter *g, QPointF c)
{
    g->save(), g->translate(c), g->setBrush(Qt::NoBrush);
    g->setPen(QPen(look::faint, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath p({-5, 3});
    p.lineTo(5, 3), p.quadTo(3.6, 1.4, 3.6, -1), p.arcTo(QRectF(-3.6, -4.8, 7.2, 7.2), 0, 180), p.quadTo(-3.6, 1.4, -5, 3);
    g->drawPath(p), g->drawLine(QPointF(-1.2, 5.4), QPointF(1.2, 5.4)), g->drawLine(QPointF(-5.5, -5.5), QPointF(5.5, 5.5));
    g->restore();
}

// The chat of a friend; with news, how many.
static void draw_chat(QPainter *g, const QPointF &c, const QColor &ink, int news, const QFont &f)
{
    if (news) {
        QString n = news > 99 ? "99+" : QString::number(news);
        QFont b = sized(f, .82, true);
        double w = qMax(20., QFontMetricsF(b).horizontalAdvance(n) + 11.);
        QRectF r(c.x() - w / 2, c.y() - 10, w, 20);
        g->setPen(Qt::NoPen), g->setBrush(QColor(0xec, 0xec, 0xef)), g->drawRoundedRect(r, 10, 10);
        g->setFont(b), g->setPen(look::back), g->drawText(r, Qt::AlignCenter, n);
        return;
    }
    QPainterPath p;
    p.addRoundedRect(QRectF(-7, -6.5, 14, 10.5), 3.5, 3.5);
    QPainterPath t(QPointF(-4, 3));
    t.lineTo(-4, 7), t.lineTo(.5, 3), t.closeSubpath();
    g->save(), g->translate(c), g->setBrush(Qt::NoBrush), g->setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)), g->drawPath(p.united(t)), g->restore();
}

// Each network is a card; its members are the lines inside.
class Lines : public QStyledItemDelegate {
public:
    static constexpr int Side = 14, Gap = 12, Foot = 8;
    using QStyledItemDelegate::QStyledItemDelegate;
    Service *service = nullptr;
    QPointer<QTreeWidget> tree;
    std::function<void(QString)> chat, call;
    mutable QElapsedTimer pressed;
    // of a network: whether it has a group to talk with, and a call going on
    static bool gathers(const QJsonObject &d) { return d["state"] == "member" && (d["group"].toObject()["can"].toInt() || news(d) || calls(d)); }
    static int calls(const QJsonObject &d) { QJsonObject g = d["group"].toObject(); return int(g["who"].toArray().size()) + g["in"].toBool(); }
    static int plus(const QJsonObject &d) { return d["mine"].toBool() ? 46 : 16; } // from the right edge to what is left of the plus
    static constexpr int Spot = 32;
    static int news(const QJsonObject &d) { return d["unread"].toInt(); }
    static bool talks(const QJsonObject &d) { return (d["up"].toBool() && d["chat"].toBool()) || news(d); }
    bool editorEvent(QEvent *e, QAbstractItemModel *, const QStyleOptionViewItem &o, const QModelIndex &i) override
    {
        if (e->type() != QEvent::MouseButtonRelease || !chat) return false;
        auto *m = static_cast<QMouseEvent *>(e);
        QJsonObject d = i.data(Data).toJsonObject();
        if (i.data(Kind).toInt() != KPeer) return false;
        if (m->button() != Qt::LeftButton || !talks(d) || m->position().x() < o.rect.right() - Side - 48 || m->position().x() > o.rect.right() - Side) return false;
        pressed.start(), chat(d["id"].toString());
        return true;
    }
    // The icons of a network. Its line may have a widget over it (the plus), and
    // then the list does not ask the delegate: so this looks at the list itself.
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::MouseButtonRelease || !tree || o != tree->viewport()) return QStyledItemDelegate::eventFilter(o, e);
        auto *m = static_cast<QMouseEvent *>(e);
        QModelIndex i = tree->indexAt(m->position().toPoint());
        if (!i.isValid() || i.data(Kind).toInt() != KNet || m->button() != Qt::LeftButton) return false;
        QJsonObject d = i.data(Data).toJsonObject();
        QRect r = tree->visualRect(i);
        double x = r.right() - Side - plus(d) + 6 - m->position().x(); // the phone is the last one
        if (!gathers(d) || x < 0 || x >= 2 * Spot || m->position().y() < r.top() + (i.row() ? Gap : 2)) return false;
        pressed.start(), (x < Spot && d["group"].toObject()["can"].toInt() && call ? call : chat)(d["id"].toString());
        return false; // the list goes on, and sees that this was not a click to close the network
    }
    static bool last(const QModelIndex &i) { return i.row() == i.model()->rowCount(i.parent()) - 1; }
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &i) const override
    {
        int k = i.data(Kind).toInt();
        return {100, k == KNet ? 46 + (i.row() ? Gap : 2) : (k == KPeer || k == KAsk ? 52 : 46) + (last(i) ? Foot : 0)};
    }
    void paint(QPainter *g, const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        QJsonObject d = i.data(Data).toJsonObject();
        int k = i.data(Kind).toInt();
        bool hot = o.state & QStyle::State_MouseOver, sel = o.state & QStyle::State_Selected, open = o.state & QStyle::State_Open;
        QRect r = o.rect.adjusted(Side, k == KNet ? (i.row() ? Gap : 2) : 0, -Side, 0);
        g->save();
        g->setRenderHint(QPainter::Antialiasing);
        // the piece of the card behind this line, round where the card ends
        g->setClipRect(r), g->setPen(Qt::NoPen), g->setBrush(look::card);
        bool top = k == KNet, bottom = k == KNet ? !open : last(i);
        g->drawRoundedRect(r.adjusted(0, top ? 0 : -20, 0, bottom ? 0 : 20), 12, 12);
        if (bottom && k != KNet) r.adjust(0, 0, 0, -Foot);
        QFont bold = sized(o.font, 1, true), small = sized(o.font, .9);
        auto put = [&](QRect a, const QFont &f, const QColor &c, const QString &t, int al = Qt::AlignVCenter) {
            g->setFont(f), g->setPen(c), g->drawText(a, al | Qt::TextSingleLine, QFontMetrics(f).elidedText(t, Qt::ElideRight, a.width()));
        };
        if (k == KNet) {
            QPointF c(r.left() + 20, r.center().y() + .5);
            g->setBrush(Qt::NoBrush), g->setPen(QPen(hot ? look::text : look::faint, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (open) g->drawPolyline(QPolygonF{c + QPointF(-3.5, -1.75), c + QPointF(0, 1.75), c + QPointF(3.5, -1.75)});
            else g->drawPolyline(QPolygonF{c + QPointF(-1.75, -3.5), c + QPointF(1.75, 0), c + QPointF(-1.75, 3.5)});
            QString n = d["count"].toString();
            int nw = QFontMetrics(small).horizontalAdvance(n), right = r.right() - plus(d);
            if (gathers(d)) {
                double end = r.right() - plus(d) + 6;
                bool busy = calls(d);
                g->setBrush(Qt::NoBrush), g->setPen(QPen(busy ? look::online : hot ? look::text : look::soft, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                g->save(), g->translate(end - Spot / 2., r.center().y() + .5), Glyph::handset(*g), g->restore();
                draw_chat(g, QPointF(end - Spot * 1.5, r.center().y() + .5), hot ? look::text : look::soft, news(d), o.font);
                right -= 2 * Spot;
            }
            put(QRect(right - nw, r.top(), nw + 1, r.height()), small, look::faint, n);
            if (d["mute"].toBool()) draw_silence(g, QPointF(right - nw - 15, r.center().y() + .5)), right -= 22;
            put(QRect(r.left() + 34, r.top(), right - nw - 10 - r.left() - 34, r.height()), bold, look::text, d["name"].toString());
        } else if (k == KPeer) {
            bool up = d["up"].toBool();
            if (hot || sel) g->setBrush(sel ? look::raised : look::over), g->drawRoundedRect(r.adjusted(6, 1, -6, -1), 9, 9);
            QString nm = d["name"].toString(), hint = d["hint"].toString();
            if (nm.isEmpty()) nm = d["ip"].toString();
            QRectF av(r.left() + 14, r.center().y() - 15.5, 32, 32);
            draw_photo(*g, av, service->photo(d), nm, bold, up);
            if (up) { // a dot on the edge: here right now, green when it is direct and yellow over the Internet of a friend
                QPointF c(av.right() - 3.5, av.bottom() - 3.5);
                g->setPen(Qt::NoPen), g->setBrush(sel ? look::raised : hot ? look::over : look::card), g->drawEllipse(c, 6.5, 6.5);
                g->setBrush(d["via"] == "bridge" ? look::relayed : look::online), g->drawEllipse(c, 4.25, 4.25);
            }
            bool talk = talks(d);
            if (talk) draw_chat(g, QPointF(r.right() - 26, r.center().y() + .5), hot || sel ? look::text : look::soft, news(d), o.font);
            int x = r.left() + 58, right = r.right() - (talk ? 50 : 18), ms = d["ms"].toInt(-1);
            QString t = !up || ms < 0 ? QString() : ms ? QString::number(ms) + " ms" : QString("< 1 ms");
            int tw = QFontMetrics(o.font).horizontalAdvance(t), w = right - x - tw - (tw ? 10 : 0), h = o.fontMetrics.height(), y = r.center().y() - h + 1;
            put(QRect(right - tw, r.top(), tw + 1, r.height()), o.font, look::soft, t);
            put(QRect(x, y - 1, w, h), up ? bold : o.font, up ? look::text : look::soft, nm);
            put(QRect(x, y + h, w, h), small, !up && (hint == "both_hard" || hint == "no_way" || apart(d)) ? look::trouble : look::faint, up ? d["ip"].toString() + "  ·  " + way(d) : why(hint, service->now));
        } else {
            int x = r.left() + 20;
            if (k == KAsk) draw_photo(*g, QRectF(r.left() + 14, r.center().y() - 15.5, 32, 32), service->photo(d), d["name"].toString(), bold), x = r.left() + 58;
            put(QRect(x, r.top(), r.right() - 18 - d["room"].toInt() - x, r.height()), o.font, k == KAsk ? look::text : look::faint, d["text"].toString());
        }
        g->restore();
    }
};

// a line that says "copied" or why something failed, and goes away
class Toast : public QLabel {
public:
    QTimer t;
    explicit Toast(QWidget *p) : QLabel(p)
    {
        setTextFormat(Qt::PlainText), setAlignment(Qt::AlignCenter), setWordWrap(true), hide();
        setMargin(9), setAttribute(Qt::WA_TransparentForMouseEvents);
        t.setSingleShot(true), connect(&t, &QTimer::timeout, this, &QWidget::hide);
    }
    void say(const QString &s, bool bad = false)
    {
        setText(s);
        setStyleSheet(QString("background:%1;color:%2;border-radius:10px").arg(bad ? "#4a2f31" : "#ececef", bad ? "#f6dcdc" : "#18191c"));
        int w = qMin(parentWidget()->width() - 48, bad ? 400 : QFontMetrics(font()).horizontalAdvance(s) + 40);
        setFixedWidth(w), setFixedHeight(heightForWidth(w));
        move((parentWidget()->width() - w) / 2, parentWidget()->height() - height() - 80);
        show(), raise(), t.start(bad ? 6000 : 1600);
    }
};
static void copy_text(const QString &s) { QGuiApplication::clipboard()->setText(s); }

// ---------------------------------------------------------------- dialogs
// As tall as its text needs at this width, now and when the text changes.
// A height that fits the screen of a small notebook, title bar included.
static int fits(const QWidget *w, int h) { return qMin(h, w->screen()->availableGeometry().height() - 40); }
// One that grew stays on the screen, with the buttons at its end. On Wayland the desktop sees to that.
static void stay(QWidget *w)
{
    const QRect all = w->screen()->availableGeometry(), f = w->frameGeometry();
    if (w->isVisible() && f.bottom() > all.bottom() && f.top() > all.top()) w->move(f.x(), qMax(all.top(), f.y() - f.bottom() + all.bottom()));
}
static void fit_to(QWidget *w)
{
    // also the size that the layout above remembers of each card: something in it may have come or gone just now
    for (auto *c : w->findChildren<QWidget *>()) if (c->layout()) c->layout()->invalidate(), c->updateGeometry();
    w->layout()->invalidate(), w->layout()->activate();
    int h = w->layout()->hasHeightForWidth() ? w->layout()->totalHeightForWidth(w->width()) : w->sizeHint().height();
    w->setMinimumHeight(h), w->resize(w->width(), h);
    if (w->isWindow() && w->isVisible()) stay(w), QTimer::singleShot(0, w, [w] { stay(w); }); // and again once it has its frame
}
class CodeDialog : public QDialog {
public:
    Service *s;
    QVBoxLayout *v = new QVBoxLayout(this);
    QLabel *msg = label("", look::trouble);
    CodeDialog(Service *sv, QWidget *p, const QString &title) : QDialog(p), s(sv)
    {
        setWindowTitle(title);
        v->setContentsMargins(18, 18, 18, 18), v->setSpacing(12);
    }
    static QLineEdit *field(bool ro)
    {
        auto *e = new QLineEdit;
        e->setReadOnly(ro), e->setMaxLength(4000);
        QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
#ifdef Q_OS_WIN
        f.setFamily("Consolas"); // it says Courier New
#endif
        f.setPointSizeF(e->font().pointSizeF() * .95), e->setFont(f);
        if (!ro) e->setPlaceholderText("elo-…");
        return e;
    }
    static void head(Card *c, const QString &t, const QString &sub)
    {
        c->in->addWidget(label(t, look::text, 1.08, true)), c->in->addWidget(label(sub, look::soft, .95)), c->in->addSpacing(4);
    }
    // the code on one line and the button that copies it
    QPushButton *copier(Card *c, QLineEdit *from, const QString &text)
    {
        auto *b = button(text, true);
        connect(b, &QPushButton::clicked, this, [b, from, text] {
            copy_text(from->text()), b->setText(T("Copied", "Copiado"));
            QTimer::singleShot(1600, b, [b, text] { b->setText(text); });
        });
        c->in->addWidget(from), c->in->addWidget(b);
        return b;
    }
    // where a code goes in, with a button that takes it from the clipboard
    void paster(Card *c, QLineEdit *to, QPushButton *then)
    {
        auto *h = new QHBoxLayout;
        auto *b = button(T("Paste", "Colar"));
        h->setSpacing(8), h->addWidget(to, 1), h->addWidget(b), c->in->addLayout(h);
        connect(b, &QPushButton::clicked, this, [to] { to->setText(QGuiApplication::clipboard()->text().simplified()), to->setCursorPosition(0), to->setFocus(); });
        connect(to, &QLineEdit::textChanged, this, [this, then](const QString &t) { say({}, false), then->setEnabled(t.contains("elo-", Qt::CaseInsensitive)); });
        connect(to, &QLineEdit::returnPressed, then, &QPushButton::click);
        c->in->addWidget(then), then->setEnabled(false);
    }
    // the line that explains a problem goes above the button of this card
    void explain(Card *c, QPushButton *over) { msg->hide(), c->in->insertWidget(c->in->indexOf(over), msg); }
    void say(const QString &t, bool bad) { tint(msg, bad ? look::trouble : look::text), msg->setText(t), msg->setVisible(!t.isEmpty()), fit(); }
    void fit() { fit_to(this); }
    void showEvent(QShowEvent *e) override { fit(), QDialog::showEvent(e); } // that one finds its place, for the size that it has now
    QJsonObject net(const QString &id) const
    {
        for (const auto &n : s->now["nets"].toArray()) if (n.toObject()["id"].toString() == id) return n.toObject();
        return {};
    }
    static void put(QLineEdit *e, QPushButton *b, QString code)
    {
        b->setEnabled(!code.isEmpty());
        if (code.isEmpty()) code = T("Getting the code ready…", "Preparando o código…");
        if (code != e->text()) e->setText(code), e->setCursorPosition(0);
    }
};

static QString confirm_title() { return T("Copy confirmation code", "Copiar código de confirmação"); }
static void copy_confirmation(Service *s, const QString &net, const QString &who, std::function<void(QString, bool)> notify)
{
    s->send("confirm " + net + " " + who, [s, notify](const QString &e) {
        if (!e.isEmpty()) return notify(problem(e), true);
        copy_text(s->made);
        notify(T("Code copied. Your friend has 15 minutes to paste it.", "Código copiado. Seu amigo tem 15 minutos para colar."), false);
    });
}

static QJsonObject friend_of(const Service *s, const QString &id);
static constexpr int HelpAfter = 15; // seconds until a code is offered, for when nothing gets through
// For the owner: the code of the friend goes in, the invitation that only
// that Elo opens comes out, and then who asks to get in, with name and photo.
class InviteDialog : public CodeDialog {
public:
    enum Step { Code, Send, Who, Done };
    QString id, who, acceptedPeer, acceptedName;
    bool entered = false; // the accepted friend connected, at least once
    QTimer slow;          // runs while it is too soon to offer the confirmation code
    QPushButton *confirmCode = button(confirm_title());
    int step = -1;
    Card *one = new Card, *two = new Card, *three = new Card, *four = new Card, *five = new Card;
    QLineEdit *code = field(false), *mine = field(true), *his = field(false);
    QPushButton *make = button(T("Create invitation", "Criar convite"), true), *copy, *see = button(T("Continue", "Continuar"), true),
        *yes = button(T("Accept", "Aceitar"), true), *no = button(T("Refuse", "Recusar")), *more = button(T("Invite somebody else", "Convidar outra pessoa"), true);
    Avatar *face = new Avatar(56);
    QLabel *name = label("", look::text, 1.2, true), *wants = label("", look::soft, .95), *in = label("", look::text, 1.08, true),
        *still = label(T("If your friend is still waiting, send this code to paste in Follow the request. Keep Elo open on both PCs to try again.", "Se seu amigo ainda estiver esperando, mande este código para ele colar em Acompanhar o pedido. Deixem o Elo aberto nos dois PCs para tentar de novo."), look::soft, .95);
    InviteDialog(Service *sv, QWidget *p, const QString &n) : CodeDialog(sv, p, T("Invite friends", "Convidar amigos")), id(n)
    {
        head(one, T("1. Paste the code of your friend", "1. Cole o código do seu amigo"), T("Your friend presses Join in Elo and sends you the code that appears.", "Seu amigo clica em Entrar no Elo e manda para você o código que aparece."));
        paster(one, code, make);
        head(two, T("2. Send this invitation", "2. Mande este convite"), T("Only the Elo of your friend can open it. Nobody else can read your IP address in it.", "Só o Elo do seu amigo consegue abrir. Ninguém mais consegue ler seu IP nele."));
        copy = copier(two, mine, T("Copy invitation", "Copiar convite"));
        head(three, T("3. Wait for your friend here", "3. Espere seu amigo aqui"), T("The request shows up by itself. If your friend gets a reply code, paste it here.", "O pedido aparece sozinho. Se aparecer um código de resposta para o seu amigo, cole aqui."));
        paster(three, his, see);
        auto *h = new QHBoxLayout;
        auto *t = new QVBoxLayout;
        t->setSpacing(2), t->addStretch(), t->addWidget(name), t->addWidget(wants), t->addStretch();
        h->setSpacing(14), h->addWidget(face), h->addLayout(t, 1), four->in->addLayout(h), four->in->addSpacing(6);
        auto *q = new QHBoxLayout;
        q->setSpacing(8), q->addWidget(no, 1), q->addWidget(yes, 1), four->in->addLayout(q);
        for (QWidget *x : QList<QWidget *>{in, still, confirmCode, more}) five->in->addWidget(x);
        connect(confirmCode, &QPushButton::clicked, this, [this] {
            copy_confirmation(s, id, acceptedPeer, [w = QPointer<InviteDialog>(this)](QString text, bool error) {
                if (w && w->step == Done) w->say(text, error);
            });
        });
        for (auto *c : {one, two, three, four, five}) v->addWidget(c);
        v->addStretch();
        connect(make, &QPushButton::clicked, this, [this] {
            s->send("invite " + id + " " + code->text().left(3000), [w = QPointer<InviteDialog>(this)](const QString &e) {
                if (!w) return;
                if (!e.isEmpty()) return w->say(problem(e), true);
                w->mine->setText(w->s->made), w->mine->setCursorPosition(0), w->code->clear(), w->go(Send);
            });
        });
        connect(see, &QPushButton::clicked, this, [this] {
            if (his->text().simplified() == mine->text()) return say(problem("own"), true);
            s->send("paste " + his->text().left(3000), [w = QPointer<InviteDialog>(this)](const QString &e) {
                if (!w) return;
                if (!e.isEmpty()) return w->say(problem(e), true);
                w->his->clear(); // the next news has who it is
            });
        });
        connect(yes, &QPushButton::clicked, this, [this] { answer("admit "); });
        connect(no, &QPushButton::clicked, this, [this] { answer("refuse "); });
        connect(more, &QPushButton::clicked, this, [this] { mine->clear(), go(Code); });
        slow.setSingleShot(true), connect(&slow, &QTimer::timeout, this, &InviteDialog::fill);
        connect(s, &Service::changed, this, &InviteDialog::fill);
        connect(s, &Service::photoReady, this, &InviteDialog::fill);
        resize(400, 10), go(Code), fill();
    }
    void answer(const QString &how)
    {
        bool in_ = how == "admit ";
        yes->setEnabled(false), no->setEnabled(false);
        s->send(how + id + " " + who, [w = QPointer<InviteDialog>(this), in_, nm = name->text()](const QString &e) {
            if (!w) return;
            w->yes->setEnabled(true), w->no->setEnabled(true);
            if (!e.isEmpty()) return w->say(problem(e), true);
            QString peer = w->who;
            w->who.clear();
            if (in_) w->accepted(peer, nm);
            else w->back();
        });
    }
    // Accepted is not connected: between the two there may be no way at all.
    void accepted(const QString &peer, const QString &nm)
    {
        acceptedPeer = peer, acceptedName = nm, entered = false;
        slow.start(HelpAfter * 1000), settle(), go(Done);
    }
    void settle()
    {
        const QJsonObject p = friend_of(s, acceptedPeer);
        QString h = p["hint"].toString();
        entered = entered || p["up"].toBool();
        bool trying = p.isEmpty() || h == "connecting" || h == "starting";
        QString text = entered ? acceptedName + T(" is in", " entrou") : T("You accepted ", "Você aceitou ") + acceptedName + (trying ? T(". Connecting…", ". Conectando…") : T(", but there is no connection yet", ", mas ainda não conectou"));
        bool ask = !entered && !(trying && slow.isActive());
        if (in->text() == text && still->isHidden() == !ask) return;
        if (entered) msg->hide(); // about a code that nobody needs now
        in->setText(text), still->setVisible(ask), confirmCode->setVisible(ask), fit();
    }
    void back() { go(mine->text().isEmpty() ? Code : Send); }
    void go(int to)
    {
        if (step == to) return;
        step = to;
        if (to == Who) msg->hide(), four->in->insertWidget(1, msg);
        else if (to == Done) explain(five, more);
        else explain(to == Code ? one : three, to == Code ? make : see);
        one->setVisible(to == Code), two->setVisible(to == Send), three->setVisible(to == Send), four->setVisible(to == Who), five->setVisible(to == Done);
        fit();
        if (to == Code) code->setFocus();
        else (to == Send ? copy : to == Who ? yes : more)->setFocus();
    }
    void fill()
    {
        if (step == Done) settle();
        QJsonObject n = net(id), a;
        for (const auto &x : n["asks"].toArray()) if (a.isEmpty() || x.toObject()["id"].toString() == who) a = x.toObject();
        if (a.isEmpty()) { // somebody else decided, or gave up
            if (step == Who && yes->isEnabled()) who.clear(), back();
            return;
        }
        if (!yes->isEnabled()) return; // the answer is on its way
        who = a["id"].toString(), a["up"] = true;
        face->showPeer(s, a);
        QString nm = a["name"].toString();
        if (name->text() == nm && step == Who) return;
        name->setText(nm), wants->setText(T("wants to join ", "quer entrar em ") + n["name"].toString());
        step == Who ? fit() : go(Who);
    }
};

// For the friend: send the code of this Elo, open the invitation made for it,
// and wait. The reply code only appears when the request did not get there.
class JoinDialog : public CodeDialog {
public:
    Card *approval = new Card;
    QLineEdit *confirmation = field(false);
    QPushButton *finish = button(T("Confirm membership", "Confirmar entrada"), true);
    QString id;
    Card *one = new Card, *two = new Card, *three = new Card, *four = new Card;
    QLineEdit *mine = field(true), *inv = field(false), *rep = field(true);
    QPushButton *send, *join = button(T("Continue", "Continuar"), true), *copy;
    QLabel *asking = label("", look::text, 1.08, true), *how = label("", look::soft, .95);
    QSet<QString> before;
    QElapsedTimer since;
    QTimer beat;
    qint64 asked = 0;
    bool waiting = false;
    JoinDialog(Service *sv, QWidget *p, const QString &n = {}) : CodeDialog(sv, p, T("Join a network", "Entrar numa rede")), id(n)
    {
        head(one, T("1. Send your code", "1. Mande seu código"), T("To whoever is inviting you. It says nothing about you, and changes each time you open Elo.", "Para quem vai convidar você. Ele não diz nada sobre você e muda toda vez que você abre o Elo."));
        send = copier(one, mine, T("Copy code", "Copiar código"));
        head(two, T("2. Paste the invitation", "2. Cole o convite"), T("It comes back made for your code. Keep Elo open until then.", "Ele volta feito para o seu código. Deixe o Elo aberto até lá."));
        paster(two, inv, join), explain(two, join);
        three->in->addWidget(asking), three->in->addWidget(how);
        head(four, T("Send this reply", "Mande esta resposta"), T("The request did not get there by itself. Send this code to whoever invited you, and keep Elo open.", "O pedido não chegou sozinho. Mande este código para quem convidou você e deixe o Elo aberto."));
        copy = copier(four, rep, T("Copy reply", "Copiar resposta"));
        head(approval, T("Already accepted?", "Já foi aceito?"),
             T("Paste the confirmation code from the owner. You can join even while Elo is still trying to connect the two PCs.", "Cole o código de confirmação do dono da rede. Você pode entrar enquanto o Elo ainda tenta conectar os dois PCs."));
        confirmation->setMaxLength(CODE_MAX + 100);
        paster(approval, confirmation, finish);
        connect(finish, &QPushButton::clicked, this, [this] {
            s->send("finish " + id + " " + confirmation->text().simplified(), [w = QPointer<JoinDialog>(this)](const QString &e) {
                if (w && !e.isEmpty()) w->say(problem(e), true);
            });
        });
        approval->hide();
        for (auto *c : {one, two, three, four, approval}) v->addWidget(c);
        v->addStretch(), three->hide(), four->hide();
        connect(join, &QPushButton::clicked, this, [this] {
            QSet<QString> had;
            for (const auto &x : s->now["nets"].toArray()) if (x.toObject()["state"] == "joining") had << x.toObject()["id"].toString();
            s->send("paste " + inv->text().left(3000), [w = QPointer<JoinDialog>(this), had](const QString &e) {
                if (!w) return;
                if (!e.isEmpty()) return w->say(problem(e), true);
                w->before = had, w->waiting = true; // the next news has the network
            });
        });
        connect(s, &Service::changed, this, &JoinDialog::fill);
        beat.setInterval(500), connect(&beat, &QTimer::timeout, this, &JoinDialog::fill);
        if (!id.isEmpty()) wait();
        fill(), resize(400, 10), fit();
        if (id.isEmpty()) send->setFocus();
    }
    void wait()
    {
        asked = net(id)["asked"].toInteger(), since.start(), beat.start();
        one->hide(), two->hide(), three->show(), explain(approval, finish), fit();
    }
    void fill()
    {
        if (waiting) { // the network that was not there before, or any still waiting
            QString found;
            for (const auto &x : s->now["nets"].toArray()) {
                QJsonObject o = x.toObject();
                if (o["state"] == "joining" && (found.isEmpty() || !before.contains(o["id"].toString()))) found = o["id"].toString();
            }
            waiting = false;
            if (found.isEmpty()) return say(T("You are already in this network. Elo now has the new address of its owner and is trying to connect.", "Você já está nesta rede. O Elo pegou o endereço novo do dono dela e está tentando conectar."), false);
            id = found, wait();
        }
        if (id.isEmpty()) return put(mine, send, s->now["code"].toString());
        QJsonObject n = net(id);
        if (n["state"] == "member") return accept();
        if (n.isEmpty()) return;
        bool heard = n["heard"].toBool(), delayed = asked + since.elapsed() / 1000 >= HelpAfter, late = !heard && delayed;
        if (approval->isHidden() == delayed) approval->setVisible(delayed), fit();
        QString t = T("Asking to join ", "Pedindo para entrar em ") + n["name"].toString(),
                h = heard ? T("Your request arrived. Now the owner of the network has to accept it.", "Seu pedido chegou. Agora o dono da rede precisa aceitar.")
                  : late ? T("Still trying.", "Ainda tentando.") : T("Looking for the PC of the owner of the network…", "Procurando o PC do dono da rede…");
        put(rep, copy, n["code"].toString());
        if (asking->text() == t && how->text() == h && four->isHidden() == !late) return;
        asking->setText(t), how->setText(h);
        if (four->isHidden() == late) four->setVisible(late), late ? copy->setFocus() : void();
        fit();
    }
};

// One line of text, for the name of a network.
class NameDialog : public QDialog {
public:
    QLineEdit *e = new QLineEdit;
    QPushButton *go;
    NameDialog(QWidget *p, const QString &title, const QString &sub, const QString &old, const QString &yes, std::function<void(QString)> done) : QDialog(p)
    {
        setWindowTitle(title);
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 18, 18, 18);
        auto *c = new Card;
        go = button(yes, true);
        e->setMaxLength(32), e->setText(old), e->setPlaceholderText(T("Name of the network", "Nome da rede")), e->selectAll();
        CodeDialog::head(c, title, sub), c->in->addWidget(e), c->in->addWidget(go), v->addWidget(c);
        go->setEnabled(!old.isEmpty());
        connect(e, &QLineEdit::textChanged, this, [this](const QString &t) { go->setEnabled(!t.trimmed().isEmpty()); });
        connect(e, &QLineEdit::returnPressed, go, &QPushButton::click);
        connect(go, &QPushButton::clicked, this, [this, done] { done(e->text().trimmed()), accept(); });
        resize(360, 10), fit_to(this), e->setFocus();
    }
};
// "Are you sure?"
class SureDialog : public QDialog {
public:
    SureDialog(QWidget *p, const QString &title, const QString &q, const QString &more, const QString &yes, std::function<void()> done, const QString &not_that = T("Cancel", "Cancelar")) : QDialog(p)
    {
        setWindowTitle(title);
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 18, 18, 18), v->setSpacing(14);
        auto *c = new Card;
        CodeDialog::head(c, q, more), v->addWidget(c);
        auto *h = new QHBoxLayout;
        auto *no = button(not_that), *ok = button(yes, true);
        h->addWidget(no, 1), h->addWidget(ok, 1), h->setSpacing(8), v->addLayout(h);
        connect(no, &QPushButton::clicked, this, &QDialog::reject);
        connect(ok, &QPushButton::clicked, this, [this, done] { done(), accept(); });
        resize(360, 10), fit_to(this), no->setFocus();
    }
};

// ---------------------------------------------------------------- one friend
static QJsonObject friend_of(const Service *s, const QString &id)
{
    for (const auto &x : s->now["peers"].toArray()) if (x.toObject()["id"].toString() == id) return x.toObject();
    return {};
}
static QJsonObject net_of(const Service *s, const QString &id)
{
    for (const auto &x : s->now["nets"].toArray()) if (x.toObject()["id"] == id) return x.toObject();
    return {};
}
static std::function<void(int16_t *)> plugins_voice(); // plugins_ui.h
static QString called(const QJsonObject &p) { return p["name"].toString().isEmpty() ? p["ip"].toString() : p["name"].toString(); }
static QString millis(double ms) { return ms < 0 ? QString("—") : QLocale().toString(ms, 'f', ms < 10 ? 1 : 0) + " ms"; }

// The last pings as bars, the newest on the right; a lost one is a mark below.
class Bars : public QWidget {
public:
    static constexpr int Many = 40;
    QList<double> v; // -1 lost
    Bars() { setFixedHeight(64); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.setPen(Qt::NoPen);
        double top = 1, step = double(width()) / Many;
        for (double x : v) top = qMax(top, x);
        for (int i = 0; i < Many; i++) {
            int at = int(v.size()) - Many + i;
            double x = at < 0 ? 0 : v[at], h = at < 0 || x < 0 ? 3 : qMax(3., x / top * height());
            g.setBrush(at < 0 ? look::raised : x < 0 ? look::trouble : look::soft);
            g.drawRoundedRect(QRectF(i * step + 1, height() - h, step - 2, h), 1.5, 1.5);
        }
    }
};
// Pings a friend once a second while it is open.
class PingDialog : public QDialog {
public:
    Service *s;
    QString id;
    QLabel *big = label("—", look::text, 2.2, true), *sub = label("", look::soft, .95), *msg = label("", look::trouble, .95), *low = label("—"), *mid = label("—"), *high = label("—"), *lost = label("—");
    Bars *bars = new Bars;
    QTimer beat;
    QHash<int, QElapsedTimer> out; // sent, no answer yet
    int seq = 0, got = 0, gone = 0;
    double least = 0, most = 0, sum = 0;
    PingDialog(Service *sv, QWidget *p, const QString &who) : QDialog(p), s(sv), id(who)
    {
        QJsonObject f = friend_of(s, id);
        setWindowTitle(T("Ping ", "Ping em ") + called(f));
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 18, 18, 18), v->setSpacing(12);
        auto *c = new Card;
        sub->setText(called(f) + "  ·  " + f["ip"].toString());
        c->in->addWidget(sub), c->in->addWidget(big), c->in->addWidget(bars), c->in->addSpacing(6);
        auto *g = new QGridLayout;
        g->setVerticalSpacing(1);
        int at = 0;
        for (auto &x : QList<QPair<QString, QLabel *>>{{T("Lowest", "Menor"), low}, {T("Average", "Média"), mid}, {T("Highest", "Maior"), high}, {T("Lost", "Perdidos"), lost}})
            g->addWidget(label(x.first, look::faint, .9), 0, at), g->addWidget(x.second, 1, at), g->setColumnStretch(at++, 1);
        c->in->addLayout(g), c->in->addWidget(msg), msg->hide(), v->addWidget(c);
        beat.setInterval(1000);
        connect(&beat, &QTimer::timeout, this, &PingDialog::next);
        connect(s, &Service::pong, this, [this](int n, double ms) {
            if (!out.remove(n)) return;
            least = got ? qMin(least, ms) : ms, most = qMax(most, ms), sum += ms, got++;
            add(ms);
        });
        resize(360, 10), fit_to(this), beat.start(), next();
    }
    void add(double ms)
    {
        bars->v << ms;
        if (bars->v.size() > Bars::Many) bars->v.removeFirst();
        bars->update(), big->setText(ms < 0 ? T("No answer", "Sem resposta") : millis(ms));
        if (got) low->setText(millis(least)), mid->setText(millis(sum / got)), high->setText(millis(most));
        lost->setText(QString("%1/%2").arg(gone).arg(got + gone));
    }
    void trouble(const QString &e)
    {
        if (msg->text() == e) return;
        msg->setText(e), msg->setVisible(!e.isEmpty()), fit_to(this);
    }
    void next()
    {
        QList<int> late;
        for (auto i = out.begin(); i != out.end(); ++i) if (i->elapsed() > 2500) late << i.key();
        std::sort(late.begin(), late.end());
        for (int n : late) out.remove(n), gone++, add(-1);
        int n = ++seq;
        out[n].start();
        s->send(QString("ping %1 ").arg(n) + id, [w = QPointer<PingDialog>(this), n](const QString &e) {
            if (!w) return;
            if (!e.isEmpty()) w->out.remove(n), w->big->setText("—"); // never sent, so not lost
            w->trouble(e.isEmpty() ? QString() : problem(e == "unknown" ? "not_up" : e));
        });
    }
};
// Everything Elo knows about a friend; a click copies what is worth copying.
class FriendDialog : public QDialog {
public:
    Service *s;
    QString id;
    QHash<QString, QLabel *> key, val;
    QHash<QString, Glyph *> cp;
    QLabel *title = label("", look::text, 1.25, true), *sub = label("", look::soft, .95);
    Avatar *avatar = new Avatar(40);
    QPushButton *ping = button("Ping", true);
    QElapsedTimer since;
    double rx = -1, tx = -1;
    QString speed = "—";
    QTabWidget *tabs = new QTabWidget;
    Hint *how = new Hint(T("How did we connect?", "Como nos conectamos?"), ""), *because = new Hint(T("Why is it not direct?", "Por que não é direta?"), ""), *inet = new Hint(T("What do IPv6 and NAT mean here?", "O que IPv6 e NAT querem dizer aqui?"), "");
    void row(Card *c, const QString &k, const QString &name, bool copy = false, Hint *help = nullptr)
    {
        auto *h = new QHBoxLayout;
        auto *n = label(name, look::faint, .95), *t = label("", look::text, .95);
        n->setFixedWidth(116), n->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        t->setTextInteractionFlags(Qt::TextSelectableByMouse), t->setMinimumHeight(22), key[k] = n, val[k] = t;
        h->setSpacing(6), h->addWidget(n), h->addWidget(t, 1);
        if (help) h->addWidget(help);
        if (copy) {
            auto *g = cp[k] = new Glyph(Glyph::Copy, T("Copy ", "Copiar ") + name);
            g->setFixedSize(30, 24);
            h->addWidget(g);
            connect(g, &QAbstractButton::clicked, this, [t, g] {
                copy_text(t->property("full").toString()), g->what = Glyph::Done, g->update();
                QTimer::singleShot(1200, g, [g] { g->what = Glyph::Copy, g->update(); });
            });
        }
        c->in->addLayout(h);
    }
    void put(const QString &k, const QString &t, const QString &full = {})
    {
        if (val[k]->text() != t) val[k]->setText(t);
        val[k]->setProperty("full", full);
        if (cp.contains(k)) cp[k]->setVisible(!full.isEmpty());
    }
    static QString lasting(qint64 n)
    {
        if (n < 60) return QString::number(n) + " s";
        if (n < 3600) return QString::number(n / 60) + " min";
        return n < 86400 ? QString("%1 h %2 min").arg(n / 3600).arg(n % 3600 / 60) : QString("%1 d %2 h").arg(n / 86400).arg(n % 86400 / 3600);
    }
    // access: the tab of what this friend may do here, see remote_ui.h
    FriendDialog(Service *sv, QWidget *p, const QString &who, QWidget *access = nullptr) : QDialog(p), s(sv), id(who)
    {
        setWindowTitle(T("Properties", "Propriedades"));
        auto *all = new QVBoxLayout(this), *l = new QVBoxLayout;
        auto *h = new QHBoxLayout;
        all->setContentsMargins(0, 18, 0, 0), all->setSpacing(6);
        h->setContentsMargins(18, 0, 18, 0), h->addWidget(avatar), h->setSpacing(10);
        l->setSpacing(1), l->addWidget(title), l->addWidget(sub), h->addLayout(l, 1), h->addWidget(ping, 0, Qt::AlignVCenter), all->addLayout(h), all->addWidget(tabs, 1);
        connect(s, &Service::photoReady, avatar, [this] { avatar->showPeer(s, friend_of(s, id)); });
        tabs->tabBar()->setDrawBase(false), tabs->setUsesScrollButtons(false);
        auto page = [this](const QString &name, std::initializer_list<Card *> cards) {
            auto *w = new QWidget;
            auto *v = new QVBoxLayout(w);
            v->setContentsMargins(18, 14, 18, 18), v->setSpacing(10), tabs->addTab(w, name);
            for (Card *x : cards) x->in->setSpacing(3), v->addWidget(x);
            v->addStretch();
        };
        auto *a = new Card, *b = new Card, *c = new Card;
        page(T("Connection", "Conexão"), {a, b});
        if (access) tabs->addTab(access, T("Remote access", "Acesso remoto"));
        page(T("Details", "Detalhes"), {c});
        row(a, "ip", T("IPv4 address", "Endereço IPv4"), true), row(a, "ip6", T("IPv6 address", "Endereço IPv6"), true), row(a, "nets", T("Networks", "Redes"));
        row(b, "via", T("Connection", "Conexão")), row(b, "why", T("Reason", "Motivo"), false, because), row(b, "method", T("Method", "Método"), false, how);
        row(b, "ports", T("Ports", "Portas"));
        row(b, "inet", T("Internet", "Internet"), false, inet), row(b, "carry", T("Lends Internet", "Empresta internet")), row(b, "ms", T("Delay", "Atraso"));
        row(b, "speed", T("Right now", "Agora")), row(b, "total", T("Total", "Total"));
        row(c, "ver", T("Elo version", "Versão do Elo")), row(c, "mac", T("MAC address", "Endereço MAC"), true), row(c, "key", T("Public key", "Chave pública"), true), row(c, "shake", T("Keys renewed", "Chaves trocadas"));
        connect(ping, &QPushButton::clicked, this, [this] {
            auto *q = new PingDialog(s, this, id);
            q->setAttribute(Qt::WA_DeleteOnClose), q->setModal(true), q->open();
        });
        connect(s, &Service::changed, this, &FriendDialog::fill);
        fill(), resize(430, 10), fit(), ping->setFocus();
    }
    void fit() // as tall as the longest tab, so that nothing moves when the other one opens
    {
        int tall = 0, bar = tabs->tabBar()->sizeHint().height() + 1;
        for (int i = 0; i < tabs->count(); i++) tabs->widget(i)->resize(width(), tabs->widget(i)->height()), fit_to(tabs->widget(i)), tall = qMax(tall, tabs->widget(i)->minimumHeight());
        layout()->activate();
        const int h = layout()->contentsMargins().top() + layout()->itemAt(0)->sizeHint().height() + layout()->spacing() + bar + tall;
        setMinimumHeight(qMin(h, fits(this, h))), resize(width(), fits(this, h)), stay(this);
    }
    void connection(const QJsonObject &p, bool up)
    {
        const QString via = p["via"].toString(), m = p["method"].toString(), none = "—";
        bool relay = via == "bridge";
        QString name, detail;
        auto describe = [&](const QString &method, const QString &text) { name = method, detail = text; };
        if (!up) {
            put("via", none);
        } else if (m == "checking") {
            put("via", T("Checking new path…", "Verificando novo caminho…"));
        } else if (relay) {
            put("via", T("Relay through the Internet of ", "Relay pela internet de ") + p["bridge"].toString());
            describe(T("Encrypted relay", "Relay criptografado"),
                T("A friend forwards WireGuard packets between the two PCs. Only the two ends can read the data. There is no direct port to this PC. Elo keeps trying to connect directly.",
                  "Um amigo encaminha os pacotes do WireGuard entre os dois PCs. Só as duas pontas conseguem ler os dados. Não há porta direta com esse PC. O Elo continua tentando conectar vocês diretamente."));
        } else {
            QString route = via == "LAN" || via == "router" ? T("Local network", "Rede local") : via;
            put("via", T("Direct", "Direta") + (route.isEmpty() ? "" : "  ·  " + route));
            if (m == "lan") describe(T("UDP on the LAN", "UDP na rede local"),
                T("Elo reached the other PC at its local IPv4 address. WireGuard sends UDP packets straight to that PC without going out to the Internet.",
                  "O Elo alcançou o outro PC pelo IPv4 da rede local. O WireGuard envia pacotes UDP direto para ele, sem passar pela internet."));
            else if (m == "router") describe(T("UDP via router", "UDP pelo roteador"),
                T("The PCs share a network but could not reach each other directly. The router forwards the UDP packets back onto the same network, even when Wi-Fi isolates devices.",
                  "Os PCs estão na mesma rede, mas não conseguiram se alcançar diretamente. O roteador encaminha os pacotes UDP de volta à rede local, mesmo quando o Wi-Fi isola os dispositivos."));
            else if (m == "ipv6") describe(T("Direct UDP", "UDP direto"),
                T("The PCs exchanged UDP probes over IPv6. The firewalls let the replies through and WireGuard uses the same path, without IPv4 port translation.",
                  "Os PCs trocaram pacotes de teste por UDP no IPv6. Os firewalls deixaram as respostas passar e o WireGuard usa o mesmo caminho, sem a tradução de portas do IPv4."));
            else if (m == "ipv6-500") describe(T("UDP over port 500", "UDP pela porta 500"),
                T("Some routers let IPv6 traffic through on UDP port 500, normally used by IKE. Elo reached the other end using this port. WireGuard still encrypts the tunnel.",
                  "Alguns roteadores permitem tráfego IPv6 na porta UDP 500, normalmente usada pelo IKE. O Elo conseguiu conectar por essa porta. A criptografia do túnel continua sendo do WireGuard."));
            else if (m == "mapped") describe(T("UDP port mapping", "UDP com porta mapeada"),
                T("The other PC advertised a port opened by its router. The router forwards UDP packets from that external port to Elo on the PC. Routers can do this with PCP, NAT-PMP or UPnP.",
                  "O outro PC anunciou uma porta aberta pelo roteador dele. O roteador encaminha os pacotes UDP dessa porta externa para o Elo no PC. Isso pode ser feito por PCP, NAT-PMP ou UPnP."));
            else if (m == "punch") describe("UDP hole punching",
                T("Both PCs send UDP probes to the advertised IPv4 ports. When a router uses NAT, outgoing packets create a temporary mapping that can let replies through. WireGuard uses the path that answered.",
                  "Os PCs enviam pacotes UDP de teste às portas IPv4 anunciadas. Quando há NAT, a saída cria um mapeamento temporário no roteador que pode deixar a resposta entrar. O WireGuard usa o caminho que respondeu."));
            else if (m == "seen") describe(T("UDP to observed port", "UDP na porta observada"),
                T("Elo learned the source port from a packet sent by the other PC. A UDP probe to that port got a reply, so WireGuard could use it even if the NAT had changed the port.",
                  "O Elo descobriu a porta de origem de um pacote do outro PC. O teste UDP enviado a essa porta recebeu resposta e o WireGuard pôde usá-la mesmo que o NAT tenha trocado a porta."));
            else if (m == "predict") describe(T("UDP port prediction", "UDP com previsão de porta"),
                T("The other NAT assigned ports at regular intervals. Elo tried the next ports in that sequence. A predicted port answered and WireGuard confirmed the path.",
                  "O NAT do outro lado atribuiu portas em intervalos regulares. O Elo testou as próximas portas da sequência. Uma das portas previstas respondeu e o WireGuard confirmou o caminho."));
            else if (m == "multi") describe(T("Multiple UDP ports", "Múltiplas portas UDP"),
                T("Elo tried up to 256 local UDP ports in parallel to create different NAT mappings. A reply arrived on the local port shown here and Elo kept using it for this friend.",
                  "O Elo testou até 256 portas UDP locais em paralelo para criar mapeamentos diferentes no NAT. A resposta chegou à porta local exibida aqui e o Elo manteve essa porta para este amigo."));
            else if (m == "guess") describe(T("UDP port search", "Busca de porta UDP"),
                T("Elo tried random UDP ports while the other PC could open several NAT mappings. A probe found a port that replied and WireGuard confirmed the path.",
                  "O Elo testou portas UDP aleatórias enquanto o outro PC podia abrir vários mapeamentos no NAT. Um teste encontrou uma porta que respondeu e o WireGuard confirmou o caminho."));
            else if (m == "roam") describe(T("UDP after a change", "UDP após mudança de rota"),
                T("WireGuard received authenticated packets from a new address or port and switched to it. The ports shown are the ones in use now.",
                  "O WireGuard recebeu pacotes autenticados de outro endereço ou porta e passou a usá-lo. As portas exibidas são as atuais."));
            else if (m == "tcp-in" || m == "tcp-out") describe(m == "tcp-in" ? T("Incoming TCP", "TCP de entrada") : T("Outgoing TCP", "TCP de saída"),
                T("When UDP does not connect in time, both PCs try to open TCP connections and listen for each other. Elo carries encrypted WireGuard packets over the TCP connection that worked.",
                  "Quando o UDP não conecta a tempo, os dois PCs tentam abrir conexões TCP e aceitam conexões de entrada. O Elo transporta os pacotes criptografados do WireGuard pela conexão TCP que funcionou."));
        }
        QString ports = none;
        if (!detail.isEmpty() && !relay) {
            auto number = [&](const char *key) { int n = p[key].toInt(); return n > 0 && n <= 65535 ? QString::number(n) : none; };
            ports = T("Local %1  ·  Remote %2", "Local %1  ·  Remota %2").arg(number("localPort"), number("remotePort"));
            if (!p["mapping"].toString().isEmpty()) detail += T(" Your friend saw your PC on external port %1, mapped by %2.", " Seu amigo viu seu PC na porta externa %1, mapeada por %2.").arg(number("observedPort"), p["mapping"].toString());
            else if (p["observedPort"].toInt() > 0) detail += T(" During the test your friend saw your packets coming from port %1.", " No teste, seu amigo recebeu seus pacotes com a porta de origem %1.").arg(number("observedPort"));
            detail += T("\n\nLocal is the port on this PC. Remote is the port this PC reaches. NAT can make it different from the port on your friend's PC.",
                        "\n\nLocal é a porta deste PC. Remota é a porta que este PC alcança. O NAT pode fazer com que ela seja diferente da porta no PC do seu amigo.");
        }
        put("method", name.isEmpty() ? none : name), put("ports", ports);
        how->answer(detail.isEmpty() ? QString() : "<table width='350'><tr><td><b>" + name.toHtmlEscaped() + "</b><br>" + detail.toHtmlEscaped().replace("\n", "<br>") + "</td></tr></table>");
        how->setVisible(!detail.isEmpty());
        QJsonObject o = p;
        o["up"] = up;
        QString text = reason(s->now, o);
        bool same = val["why"]->text() == text && val["why"]->isHidden() == text.isEmpty();
        put("why", text), because->answer(no_direct(s->now, o));
        if (same) return;
        for (QWidget *w : QList<QWidget *>{key["why"], val["why"], because}) w->setVisible(!text.isEmpty());
        if (isVisible()) fit(); // a line more, or less
    }
    void fill()
    {
        QJsonObject p = friend_of(s, id);
        if (p.isEmpty()) {
            if (s->alive) reject(); // no longer in any network
            else connection({}, false);
            return;
        }
        bool up = p["up"].toBool(), on = s->now["on"].toBool();
        QString none = "—", ver = p["ver"].toString(), nat = p["nat"].toString();
        QLocale l;
        avatar->showPeer(s, p);
        title->setText(called(p)), ping->setEnabled(up);
        sub->setText(up ? T("Online for ", "Online há ") + lasting(qint64(p["for"].toDouble())) : why(on ? p["hint"].toString() : "off", s->now));
        put("ip", p["ip"].toString(), p["ip"].toString());
        // the friend says it has one only since 0.5.0
        QString six = p["ip6"].toString();
        put("ip6", !six.isEmpty() ? six : up && ver.isEmpty() ? T("needs Elo 0.5.0 there", "precisa do Elo 0.5.0 lá") : up ? T("IPv6 is off on that PC", "IPv6 desligado nesse PC") : none, six);
        QStringList in;
        for (const auto &x : s->now["nets"].toArray()) if (x.toObject()["members"].toArray().contains(id)) in << x.toObject()["name"].toString();
        put("nets", in.isEmpty() ? none : in.join(", "));
        connection(p, up);
        put("carry", !p["carry"].isBool() ? !up ? none : T("needs Elo 0.21.0 there", "precisa do Elo 0.21.0 lá") : p["carry"].toBool() ? T("Yes, accepted to be a relay", "Sim, aceitou ser relay") : T("No", "Não"));
        put("inet", nat.isEmpty() ? none : QStringList{p["net6"].toBool() ? T("IPv4 and IPv6", "IPv4 e IPv6") : T("no IPv6", "sem IPv6"),
            nat == "noudp" ? T("UDP blocked", "UDP bloqueado") : nat == "hard" ? T("hard NAT", "NAT difícil") : T("easy NAT", "NAT fácil")}.join("  ·  "));
        inet->answer(net_help(s->now, p)), inet->setVisible(!nat.isEmpty());
        int ms = p["ms"].toInt(-1);
        put("ms", !up || ms < 0 ? none : ms ? QString::number(ms) + " ms" : QString("< 1 ms"));
        double r = p["rx"].toDouble(), t = p["tx"].toDouble();
        if (!up) speed = none, rx = -1;
        else if (rx < 0 || r < rx || t < tx) since.start(), rx = r, tx = t;
        else if (since.elapsed() > 2000) { // the totals are read every 3 seconds
            double k = 1000. / double(since.restart());
            speed = "↓ " + l.formattedDataSize(qint64((r - rx) * k)) + "/s   ↑ " + l.formattedDataSize(qint64((t - tx) * k)) + "/s", rx = r, tx = t;
        }
        put("speed", speed);
        put("total", "↓ " + l.formattedDataSize(qint64(r)) + "   ↑ " + l.formattedDataSize(qint64(t)));
        put("ver", !ver.isEmpty() ? ver : up ? T("older than 0.5.0", "anterior à 0.5.0") : none);
        put("mac", p["mac"].toString(), p["mac"].toString());
        QString key = QString::fromLatin1(QByteArray::fromHex(p["key"].toString().toLatin1()).toBase64()); // as wg shows it
        put("key", key.left(20) + "…", key);
        double sh = p["shake"].toDouble(-1);
        put("shake", sh < 0 ? none : lasting(qint64(sh)) + T(" ago", " atrás"));
    }
};

// The person can turn each kind off in the settings.
namespace sounds {
static QSettings &file() { static QSettings f("elo", "elo"); return f; }
static const char *key(Chime::What w) { return w == Chime::Message ? "sound/messages" : w == Chime::Online ? "sound/online" : "sound/calls"; }
static bool on(Chime::What w) { return w == Chime::Joined || file().value(key(w), true).toBool(); } // the service only tells who joined when it is wanted
static std::string device() { return file().value("voice/output").toByteArray().toStdString(); }
// "elo-window --play message": how the icon near the clock plays them
static int play(const char *what)
{
    auto w = !strcmp(what, "ringing") ? Chime::Ringing : !strcmp(what, "calling") ? Chime::Calling : !strcmp(what, "joined") ? Chime::Joined : !strcmp(what, "online") ? Chime::Online : Chime::Message;
    Chime c;
    if (!on(w) || !c.start(w, w == Chime::Ringing, device())) return 0;
    QElapsedTimer t; // the icon ends the ringing; this is only for when it cannot
    for (t.start(); !c.over() && t.elapsed() < 45000;) QThread::msleep(50);
    return 0;
}
}

// A call belongs to the application. Chat windows can be destroyed and
// recreated at any time, just like the ones displaying a file transfer.
class VoiceCall : public QObject {
    Q_OBJECT
    Service *s;
    QByteArray tag;
    QTimer pump, clock;
    QElapsedTimer since;
    bool held = false;
    std::unique_ptr<Chime> calling; // what I hear until the friend answers
    QSet<QString> here;             // the others in the call of a group
    QString rings;                  // the group that is ringing
    static QSettings &settings() { static QSettings f("elo", "elo"); return f; }
public:
    QString peer, phase;
    bool group = false; // the call of a whole network: peer is the id of the network
    bool muted = false, deaf = false, push = false, quiet = false, inputOk = false, outputOk = false;
    int volume = 100;
    std::unique_ptr<VoiceAudio> audio;
    explicit VoiceCall(Service *sv) : QObject(sv), s(sv)
    {
        pump.setTimerType(Qt::PreciseTimer);
        connect(&pump, &QTimer::timeout, this, [this] {
            VoiceAudio::Packet p;
            while (audio && audio->read(p)) {
                QByteArray frame(4, '\0');
                qToBigEndian<quint32>(p.seq, frame.data());
                frame.append(reinterpret_cast<const char *>(p.data), p.size);
                group ? s->group_speech(frame) : s->speech(tag, frame);
            }
        });
        connect(&clock, &QTimer::timeout, this, [this] {
            if (!audio) return;
            if (group && calling && since.elapsed() > 30000) calling.reset(); // it does not ring over there any more
#ifndef ELO_TEST
            inputOk = audio->running(true), outputOk = audio->running(false);
#endif
            emit changed();
        });
        connect(s, &Service::sound, this, [this](const QByteArray &id, const QByteArray &data) {
            if (!audio || id != tag || data.size() <= 4 || data.size() > VOICE_MAX + 4) return;
            VoiceAudio::Packet packet;
            packet.seq = qFromBigEndian<quint32>(data.constData());
            packet.size = int(data.size()) - 4;
            memcpy(packet.data, data.constData() + 4, packet.size);
            audio->receive(packet);
        });
        connect(s, &Service::phone, this, &VoiceCall::eventFromService);
        connect(s, &Service::changed, this, [this] {
            if (!s->alive && busy()) finish("lost");
            groups();
        });
        connect(s, &Service::group_sound, this, [this](const QString &who, const QByteArray &data) {
            if (!audio || !group || data.size() <= 4 || data.size() > VOICE_MAX + 4 || !here.contains(who)) return;
            VoiceAudio::Packet packet;
            packet.seq = qFromBigEndian<quint32>(data.constData());
            packet.size = int(data.size()) - 4;
            memcpy(packet.data, data.constData() + 4, packet.size);
            audio->receive(packet, who.toUInt(nullptr, 16));
        });
        connect(s, &Service::group_end, this, [this](const QString &what, const QString &why) { if (what == "call" && group) finish(why); });
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { if (busy()) end(); });
    }
    bool busy() const { return !peer.isEmpty(); }
    bool live() const { return phase == "live"; }
    bool incoming() const { return phase == "incoming"; }
    QString summary() const
    {
        if (incoming()) return T("Incoming call", "Chamada recebida");
        if (!live()) return T("Calling…", "Chamando…");
        qint64 t = since.elapsed() / 1000;
        QString clock_ = QString("%1:%2").arg(t / 60, 2, 10, QChar('0')).arg(t % 60, 2, 10, QChar('0'));
        return !group ? clock_ : here.isEmpty() ? T("Waiting for the others", "Esperando os outros") : clock_;
    }
    bool speaking(const QString &who) const { return audio && group && audio->speaking(who.toUInt(nullptr, 16)); }
    bool speaking() const { return audio && audio->speaking(); }
    // the call of a network: starts it, or comes into the one that is there
    void join(const QString &net)
    {
        if (busy()) return emit notice(net, problem("busy"));
        s->send("gcall " + net, [this, net](const QString &e) {
            if (!e.isEmpty()) return void(emit notice(net, e == "full" ? T("The call is full: 8 people", "A chamada está cheia: 8 pessoas") : problem(e)));
            if (busy()) return;
            group = true, peer = net, here.clear();
            open_audio();
#ifndef ELO_TEST
            if (net_of(s, net)["group"].toObject()["who"].toArray().isEmpty() && sounds::on(Chime::Calling)) calling = std::make_unique<Chime>(), calling->start(Chime::Calling, true, sounds::device());
#endif
            groups(), emit changed();
        });
    }
    void dial(const QString &who)
    {
        if (busy()) return;
        s->send("voice dial " + who, [this, who](const QString &e) {
            if (!e.isEmpty()) emit notice(who, e == "busy" ? T("Already in a call", "Já tem uma chamada em andamento") : problem(e));
        });
    }
    void answer() { if (incoming()) s->send("voice answer " + QString::fromLatin1(tag)); }
    void end()
    {
        if (!busy()) return;
        if (audio) audio->microphone(false);
        s->send(group ? QString("gleave") : "voice end " + QString::fromLatin1(tag));
        finish("ended");
    }
    void levels()
    {
        if (!audio) return;
        bool send = !muted && (!push || held);
        audio->quiet(quiet), audio->microphone(send);
        if (!send) pump.stop();
        else if (!pump.isActive()) pump.start(10);
        audio->volume = deaf ? 0 : volume;
    }
    void hold(bool on) { held = on; levels(); }
    void setPush(bool on)
    {
        push = on, held = false;
        settings().setValue("voice/hold", on);
        levels();
        emit changed();
    }
    void setQuiet(bool on)
    {
        quiet = on;
        settings().setValue("voice/quiet", on);
        levels();
    }
    void setVolume(int n)
    {
        volume = n;
        settings().setValue("voice/volume", volume);
        levels();
    }
    QByteArray device(bool mic) const { return settings().value(mic ? "voice/input" : "voice/output").toByteArray(); }
    void select(bool mic, const QByteArray &id)
    {
        if (!audio) return;
        settings().setValue(mic ? "voice/input" : "voice/output", id);
        if (mic) audio->microphone(false);
        (mic ? inputOk : outputOk) = audio->start(mic, id.toStdString());
        levels();
        emit changed();
    }
signals:
    void changed();
    void notice(const QString &id, const QString &text);
    void ring(const QString &id);
private:
    void finish(const QString &why)
    {
        QString id = peer;
        pump.stop(), clock.stop(), audio.reset(), calling.reset();
        peer.clear(), phase.clear(), tag.clear(), here.clear(), group = false;
        if (why != "ended") emit notice(id, why == "declined" ? T("Call declined", "Chamada recusada")
            : why == "full" ? T("The call is full: 8 people", "A chamada está cheia: 8 pessoas") : why == "busy" ? T("Busy", "Em outra chamada") : why == "missed" ? T("No answer", "Sem resposta")
            : T("Call disconnected", "Chamada desconectada"));
        emit changed();
    }
    void eventFromService(const QByteArray &line)
    {
        const auto parts = line.split(' ');
        if (parts.size() != 4) return;
        QString op = QString::fromLatin1(parts[1]), id = QString::fromLatin1(parts[2]);
        if (op == "incoming" || op == "calling") {
            if (busy()) return;
            peer = id, tag = parts[3], phase = op;
#ifndef ELO_TEST
            if (op == "calling" && sounds::on(Chime::Calling)) calling = std::make_unique<Chime>(), calling->start(Chime::Calling, true, sounds::device());
#endif
            emit changed();
            if (incoming()) emit ring(peer);
            return;
        }
        if (parts[3] != tag || id != peer) return;
        if (op != "live") return finish(op);
        if (live()) return;
        open_audio();
        emit changed();
    }
    // who is in the call of the group, and whether one rings
    void groups()
    {
        QString ringing;
        for (const auto &x : s->now["nets"].toArray()) if (QJsonObject n = x.toObject(); n["group"].toObject()["ring"].toBool()) ringing = n["id"].toString();
        if (ringing != rings) {
            rings = ringing;
            if (!rings.isEmpty()) emit ring(rings);
        }
        if (!group) return;
        QSet<QString> now;
        for (const auto &x : net_of(s, peer)["group"].toObject()["who"].toArray()) now << x.toString();
        for (const QString &w : here) if (!now.contains(w) && audio) audio->forget(w.toUInt(nullptr, 16));
        if (here.isEmpty() && !now.isEmpty()) calling.reset(), since.start();
        if (now != here) here = now, emit changed();
    }
    void open_audio()
    {
        phase = "live";
        calling.reset(), since.start();
        muted = deaf = held = false;
        push = settings().value("voice/hold", false).toBool();
        quiet = settings().value("voice/quiet", false).toBool();
        volume = qBound(0, settings().value("voice/volume", 100).toInt(), 100);
        audio.reset(new VoiceAudio), audio->through(plugins_voice());
#ifndef ELO_TEST
        outputOk = audio->start(false, device(false).toStdString());
        inputOk = audio->start(true, device(true).toStdString());
#else
        inputOk = outputOk = true; // tests feed both callbacks directly
#endif
        levels();
        clock.start(1000);
    }
};

// On Wayland only a new surface comes to the front, so the window is hidden and
// shown again. That takes the dialogs over it from the screen too, while Qt
// still waits for them: the window below would not react to anything, not even
// to its close button. They are hidden first and shown again after it.
static void to_front(QWidget *w)
{
    if (QWidget *menu = QApplication::activePopupWidget()) menu->close();
    QWidgetList over{w};
    QSet<QWidget *> waits;
    bool files = false; // the file dialog of the desktop stays by itself, and asking for another one would lose its place
    for (int i = 0; i < over.size(); i++)
        for (QWidget *t : QApplication::topLevelWidgets()) {
            if (!t->isVisible() || t->windowType() != Qt::Dialog || !t->parentWidget() || t->parentWidget()->window() != over[i] || over.contains(t)) continue;
            over << t, files |= qobject_cast<QFileDialog *>(t) != nullptr;
        }
    if (!files) {
        for (int i = int(over.size()); i-- > 0; over[i]->hide()) if (over[i]->isModal()) waits << over[i];
        for (QWidget *t : over) if (auto *d = qobject_cast<QDialog *>(t); d && waits.contains(t)) d->open(); else t->show();
    }
    over.last()->raise(), over.last()->activateWindow();
}
#include "voice_ui.h"

#include "chat_ui.h"

// ---------------------------------------------------------------- updates
// Asks GitHub and GitLab for the newest release, and installs it. Every release
// has a list of its files (SHA256SUMS) signed by the key of the project: that
// signature, not the site, decides what is a new version. The service gets the
// same list, checks it by itself, and has no network while a newer version is
// out. elo-update checks everything again as root before it installs.
class Updater : public QObject {
    Q_OBJECT
public:
    enum State { Idle, Checking, Latest, Found, Unreachable, Working, Done, Reboot, Failed } state = Idle;
    QString version, notes, step, trouble; // of the newest release
    explicit Updater(QObject *p) : QObject(p) {}
    static bool newer(const QString &v) { return QVersionNumber::fromString(v) > QVersionNumber::fromString(ELO_VERSION); }
    void check() // when the window opens, and when the service says that it is time
    {
        if (state == Checking || state == Working || state == Done || state == Reboot) return;
        set(Checking);
        found.clear(), left = 0;
        const QList<QPair<QString, QString>> sites = mirrors();
        for (int i = 0; i < sites.size(); i++) {
            QString d = dir.filePath(QString::number(i)), latest = sites[i].first, by_version = sites[i].second;
            QDir(d).removeRecursively(), QDir().mkpath(d);
            left++;
            fetch(latest, d, {"SHA256SUMS", "SHA256SUMS.sig"}, [this, d, by_version](bool ok) {
                if (!ok) return checked();
                run(elod(), {"verify", d + "/SHA256SUMS", d + "/SHA256SUMS.sig"}, [this, d, by_version](int code, const QString &) {
                    if (!code) {
                        QFile f(d + "/SHA256SUMS");
                        QRegularExpressionMatch m;
#ifdef Q_OS_WIN
                        const char *mark = "  elo-vpn-(\\d+\\.\\d+\\.\\d+)-windows-setup\\.exe\n";
#else
                        const char *mark = "  elo-vpn-(\\d+\\.\\d+\\.\\d+)\\.tar\\.gz\n";
#endif
                        if (f.open(QIODevice::ReadOnly)) m = QRegularExpression(mark).match(f.readAll());
                        if (m.hasMatch()) found << Release{m.captured(1), d, by_version};
                    }
                    checked();
                });
            });
        }
    }
    void install()
    {
        if (state != Found && state != Failed) return;
        set(Working, T("Downloading…", "Baixando…"));
#ifdef Q_OS_WIN
        barred = false;
        download(0, "elo-vpn-" + version + "-windows-setup.exe");
#else
        run(QString::fromLocal8Bit(helper()), {"name", found[0].dir + "/SHA256SUMS"}, [this](int code, const QString &out) {
            if (code) return fail(T("This copy of Elo did not come from a package. Install it with the command of the project page: ", "Esta cópia do Elo não veio de um pacote. Instale com o comando da página do projeto: ") + "github.com/Kxinha/Elo-VPN");
            download(0, out.trimmed());
        });
#endif
    }
signals:
    void changed();
    void told(bool ok); // the service has the list
private:
    friend class Plugins; // the same sites, and the same signature
    struct Release { QString version, dir, by_version; };
    QList<Release> found; // the newest first
    QTemporaryDir dir;
    int left = 0;
#ifdef Q_OS_WIN
    bool barred = false; // the antivirus stopped the new version
    static QString elod() { return QCoreApplication::applicationDirPath() + "/elod.exe"; }
    // "elod update", as administrator; done gets its exit code, or -1 when that was not allowed
    void elevate(const QString &from, std::function<void(int)> done)
    {
        QWidget *w = QApplication::activeWindow();
        HWND over = w ? reinterpret_cast<HWND>(w->winId()) : nullptr;
        auto code = std::make_shared<int>(-1);
        // Windows asks in a window of its own; this one goes on in the meantime
        QThread *t = QThread::create([code, over, exe = QDir::toNativeSeparators(elod()), args = "update \"" + QDir::toNativeSeparators(from) + "\""] {
            SHELLEXECUTEINFOW x{};
            DWORD r = 1;
            x.cbSize = sizeof x, x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI, x.hwnd = over, x.lpVerb = L"runas", x.nShow = SW_HIDE;
            x.lpFile = reinterpret_cast<const wchar_t *>(exe.utf16()), x.lpParameters = reinterpret_cast<const wchar_t *>(args.utf16());
            (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            if (ShellExecuteExW(&x) && x.hProcess) WaitForSingleObject(x.hProcess, INFINITE), GetExitCodeProcess(x.hProcess, &r), CloseHandle(x.hProcess), *code = int(r);
            CoUninitialize();
        });
        connect(t, &QThread::finished, this, [t, code, done] { t->deleteLater(), done(*code); });
        t->start();
    }
#else
    static QString elod() { return "elod"; }
#endif
#ifdef Q_OS_WIN
    static QString barred_text()
    {
        return T("The antivirus stopped the new version, and nothing was changed. This can happen by mistake while a version is still new. Try again in a few hours, or tell us on the project page.",
                 "O antivírus barrou a versão nova, e nada foi mudado. Isso pode acontecer por engano enquanto a versão ainda é nova. Tente de novo daqui a algumas horas, ou avise na página do projeto.");
    }
#endif
    static QByteArray helper() { return qEnvironmentVariableIsSet("ELO_UPDATE") ? qgetenv("ELO_UPDATE") : QByteArray("/usr/lib/elo/elo-update"); }
    // where the newest release is, and where a certain one is (%1)
    static QList<QPair<QString, QString>> mirrors()
    {
        if (QString t = qEnvironmentVariable("ELO_UPDATE_URL"); !t.isEmpty()) return {{t, t}}; // tests; the signature is needed all the same
        return {{"https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/latest/", "https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/v%1/"},
                {"https://gitlab.com/kxinha/Elo-VPN/-/raw/updates/latest/", "https://gitlab.com/kxinha/Elo-VPN/-/raw/updates/v%1/"}};
    }
    void set(State s, const QString &t = {}) { state = s, step = t; emit changed(); }
    void fail(const QString &t) { trouble = t, set(Failed); }
    QProcess *run(const QString &program, const QStringList &args, std::function<void(int, const QString &)> done)
    {
        auto *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::MergedChannels), p->setStandardInputFile(QProcess::nullDevice());
        connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus how) { p->deleteLater(), done(how == QProcess::NormalExit ? code : -1, QString::fromUtf8(p->readAll())); });
        connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) p->deleteLater(), done(-1, p->errorString()); });
        p->start(program, args);
        return p;
    }
    // from a site into the folder to; done hears whether all of them came
#ifdef Q_OS_WIN
    void fetch(const QString &base, const QString &to, const QStringList &names, std::function<void(bool)> done, int seconds = 20)
    {
        auto why = std::make_shared<DWORD>(0);
        QThread *t = QThread::create([=, plain = qEnvironmentVariableIsSet("ELO_UPDATE_URL")] {
            for (const QString &n : names)
                if (!*why) *why = elo_download(reinterpret_cast<const wchar_t *>((base + n).utf16()), reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(to + "/" + n).utf16()), plain, seconds, 100000000);
        });
        connect(t, &QThread::finished, this, [this, t, why, done] { t->deleteLater(), barred = barred || elo_barred(*why), done(!*why); });
        t->start();
    }
#else
    void fetch(const QString &base, const QString &to, const QStringList &names, std::function<void(bool)> done, int seconds = 20)
    {
        QStringList a{"-fsSL", "--connect-timeout", "10", "--max-time", QString::number(seconds), "--max-filesize", "100000000"};
        if (!qEnvironmentVariableIsSet("ELO_UPDATE_URL")) a << "--proto" << "=https" << "--proto-redir" << "=https";
        a << "--fail-early";
        for (const QString &n : names) a << "-o" << to + "/" + n << base + n;
        run("curl", a, [done](int code, const QString &) { done(!code); });
    }
#endif
    void checked()
    {
        if (--left) return;
        if (found.isEmpty()) return set(Unreachable);
        std::stable_sort(found.begin(), found.end(), [](const Release &a, const Release &b) { return QVersionNumber::fromString(a.version) > QVersionNumber::fromString(b.version); });
        found.erase(std::remove_if(found.begin(), found.end(), [v = found[0].version](const Release &x) { return x.version != v; }), found.end());
        version = found[0].version, tell();
        if (!newer(version)) return set(Latest);
        // what is new, only if it is the text that was signed
        fetch(found[0].by_version.arg(version), found[0].dir, {"CHANGES.txt"}, [this](bool ok) {
            QFile f(found[0].dir + "/CHANGES.txt");
            notes = ok && matches(found[0].dir, "CHANGES.txt") && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.read(20000)).trimmed() : QString();
            set(Found);
        });
    }
    void tell()
    {
        QStringList a{"release"};
        for (const char *n : {"/SHA256SUMS", "/SHA256SUMS.sig"})
            if (QFile f(found[0].dir + n); f.open(QIODevice::ReadOnly)) a << QString::fromLatin1(f.readAll().toHex());
        if (QString at = qEnvironmentVariable("ELO_SOCK"); !at.isEmpty()) a = QStringList{"--sock", at} + a; // tests
        run(elod(), a, [this](int code, const QString &) { emit told(!code); });
    }
    static bool matches(const QString &d, const QString &name)
    {
        QFile f(d + "/" + name), l(d + "/SHA256SUMS");
        QCryptographicHash h(QCryptographicHash::Sha256);
        return f.open(QIODevice::ReadOnly) && l.open(QIODevice::ReadOnly) && h.addData(&f) && ("\n" + l.readAll()).contains("\n" + h.result().toHex() + "  " + name.toUtf8() + "\n");
    }
    void download(int at, const QString &name)
    {
        if (at >= found.size()) return fail(T("The download did not finish. Try again in a moment.", "O download não terminou. Tente de novo daqui a pouco."));
        fetch(found[at].by_version.arg(version), found[at].dir, {name}, [this, at, name](bool ok) {
            bool good = ok && matches(found[at].dir, name);
#ifdef Q_OS_WIN
            if (ok && !good && elo_taken(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(found[at].dir + "/" + name).utf16()))) barred = true;
            if (barred) return fail(barred_text()); // the other site has the same file
#endif
            if (!good) return download(at + 1, name);
#ifdef Q_OS_WIN
            set(Working, T("Installing. Windows asks for your permission…", "Instalando. O Windows pede a sua permissão…"));
            elevate(found[at].dir, [this](int code) {
                if (!code) return set(Done);
                fail(code < 0 ? T("Without the permission nothing was changed.", "Sem a permissão, nada foi mudado.")
                     : code == ELO_BARRED ? barred_text()
                              : T("Nothing was installed. Try again, or download the installer from the project page: ", "Nada foi instalado. Tente de novo, ou baixe o instalador na página do projeto: ") + "github.com/Kxinha/Elo-VPN");
            });
#else
            set(Working, T("Installing. The system asks for your password…", "Instalando. O sistema pede a sua senha…"));
            run("pkexec", {QString::fromLocal8Bit(helper()), "install", found[at].dir}, [this](int code, const QString &out) {
                if (!code) return set(Done);
                if (code == 3) return set(Reboot);
                if (code == 126 || code == 127) return fail(T("Without the permission nothing was changed.", "Sem a permissão, nada foi mudado."));
                QStringList l = out.trimmed().split('\n');
                fail(T("Nothing was installed. ", "Nada foi instalado. ") + l.mid(qMax(0, int(l.size()) - 3)).join('\n'));
            });
#endif
        }, 300);
    }
};
#include "plugins_ui.h"
// The two rings of the icon, drawn here because a theme may not have it.
class Logo : public QWidget {
public:
    explicit Logo(int side) { setFixedSize(side, side); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing), g.scale(width() / 56., height() / 56.);
        QLinearGradient tone(0, 0, 0, 56);
        tone.setColorAt(0, QColor(0x4a, 0x4d, 0x56)), tone.setColorAt(1, QColor(0x26, 0x28, 0x2d));
        g.setPen(QPen(QColor(255, 255, 255, 36), 1)), g.setBrush(tone), g.drawRoundedRect(QRectF(.5, .5, 55, 55), 13.5, 13.5);
        g.setPen(QPen(QColor(0xf4, 0xf4, 0xf6), 5, Qt::SolidLine, Qt::FlatCap)), g.setBrush(Qt::NoBrush);
        for (auto [c, from] : {std::pair{QPointF(21.47, 27.57), 31.3}, std::pair{QPointF(34.53, 28.43), 211.3}})
            g.drawArc(QRectF(c.x() - 11.5, c.y() - 11.5, 23, 23), int(from * 16), 335 * 16);
    }
};
// All friends need the same Elo. So a newer one is no offer: this page takes the
// place of the whole window, and only the update leads out of it.
class UpdatePage : public QWidget {
public:
    Service *s;
    Updater *u;
    QLabel *title = label("", look::text, 1.25, true), *sub = label("", look::soft), *open = label("", look::text), *head = label(T("What changed", "O que mudou"), look::text, 1, true), *step = label("", look::faint, .93), *site = label("", look::faint, .93);
    QTextEdit *notes = new QTextEdit;
    Card *card = new Card;
    QProgressBar *bar = new QProgressBar;
    QPushButton *go = button("", true);
    QElapsedTimer since; // of the last word of the service
    QTimer clock;
    UpdatePage(Service *sv, Updater *up) : s(sv), u(up)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 22, 18, 14), v->setSpacing(8);
        for (QLabel *l : {title, sub, open, step, site}) l->setAlignment(Qt::AlignCenter);
        notes->setReadOnly(true), notes->setObjectName("said"), notes->setFrameShape(QFrame::NoFrame), notes->document()->setDocumentMargin(0), notes->setMinimumHeight(40);
        notes->viewport()->setAutoFillBackground(false), tint(notes, look::soft);
        bar->setRange(0, 0), bar->setTextVisible(false);
        site->setTextFormat(Qt::RichText), site->setTextInteractionFlags(Qt::TextBrowserInteraction), site->setOpenExternalLinks(true);
        site->setText("<a style='color:#a6a8b0' href='https://github.com/Kxinha/Elo-VPN'>github.com/Kxinha/Elo-VPN</a>");
        card->in->addWidget(head), card->in->addWidget(notes, 1);
        v->addWidget(new Logo(48), 0, Qt::AlignHCenter), v->addSpacing(4), v->addWidget(title), v->addWidget(sub), v->addWidget(open), v->addSpacing(4);
        v->addWidget(card, 1), v->addStretch(), v->addWidget(bar), v->addWidget(step), v->addWidget(go), v->addWidget(site);
        connect(go, &QPushButton::clicked, this, [this] {
            if (replaced() || u->state == Updater::Done) QCoreApplication::exit(10); // the tray icon starts the new version
            else if (u->state == Updater::Found || u->state == Updater::Failed) u->install();
            else u->check();
        });
        connect(u, &Updater::changed, this, [this] {
            if (u->state == Updater::Done) QTimer::singleShot(2500, this, [] { QCoreApplication::exit(10); });
        });
        clock.setInterval(5000), connect(&clock, &QTimer::timeout, this, &UpdatePage::fill);
    }
    // somebody installed it in another way: the service is the new one already, and this window is not
    bool replaced() const { return Updater::newer(s->now["version"].toString()); }
    bool needed() const { return replaced() || Updater::newer(u->version) || !s->now["must"].toString().isEmpty(); }
    void fill()
    {
        auto st = u->state;
        bool busy = st == Updater::Working, asking = st == Updater::Checking, done = st == Updater::Done || st == Updater::Reboot || replaced();
        const QString to = replaced() ? s->now["version"].toString() : Updater::newer(u->version) ? u->version : s->now["must"].toString();
        int secs = s->now["closes"].toInt() - int(since.isValid() ? since.elapsed() / 1000 : 0), left = (secs + 59) / 60;
        title->setText(done ? T("Elo was updated", "O Elo foi atualizado") : T("Update Elo to go on", "Atualize o Elo para continuar"));
        sub->setText(st == Updater::Reboot ? T("Version %1 starts when you restart the PC.", "A versão %1 começa quando você reiniciar o PC.").arg(to)
                     : done ? T("Version %1 is installed.", "A versão %1 está instalada.").arg(to)
                            : T("Version %1 is out, and this one is %2. Friends only connect with the same version.", "Saiu a versão %1, e esta é a %2. Os amigos só se conectam com a mesma versão.").arg(to, ELO_VERSION));
        open->setText(left > 1 ? T("Your network closes in %1 minutes.", "A sua rede fecha em %1 minutos.").arg(left) : left == 1 ? T("Your network closes in 1 minute.", "A sua rede fecha em 1 minuto.")
                               : T("Your network stays closed until the update.", "A sua rede fica fechada até a atualização."));
        open->setVisible(!done && s->alive && (left > 0 || !s->now["on"].toBool()));
        if (QString t = u->notes; notes->property("have") != t) {
            QString h;
            for (const QString &l : t.split('\n', Qt::SkipEmptyParts)) h += "<p style='margin:0 0 8px 0'>" + l.toHtmlEscaped() + "</p>";
            notes->setProperty("have", t), notes->setHtml(h);
        }
        card->setVisible(!done && !u->notes.isEmpty()), bar->setVisible(busy);
        const QString asks =
#ifdef Q_OS_WIN
            T("Windows asks for permission for elod.exe, which is part of Elo.", "O Windows pede permissão para o elod.exe, que faz parte do Elo.");
#else
            T("The system asks for your password.", "O sistema pede a sua senha.");
#endif
        step->setText(done ? QString() : busy ? u->step : st == Updater::Failed ? u->trouble : st == Updater::Found ? asks
                      : st == Updater::Unreachable ? T("GitHub and GitLab did not answer. Is there Internet on this PC?", "O GitHub e o GitLab não responderam. Este PC está com internet?") : QString());
        tint(step, st == Updater::Failed || st == Updater::Unreachable ? look::trouble : look::faint), step->setVisible(!step->text().isEmpty());
        go->setVisible(st != Updater::Reboot && !busy), go->setEnabled(!asking || done);
        go->setText(done ? T("Open again", "Abrir de novo") : asking ? T("Checking…", "Verificando…") : st == Updater::Found ? T("Update now", "Atualizar agora") : T("Try again", "Tentar de novo"));
        if (left > 0 && isVisible()) { if (!clock.isActive()) clock.start(); } else clock.stop();
    }
};

class Settings : public QDialog {
public:
    enum { General, Alerts, Network, Direct, Extra, About, Pages };
    Service *s;
    QLineEdit *name = new QLineEdit, *port = new QLineEdit;
    Switch *guard = new Switch, *lan = new Switch, *help = new Switch, *relay = new Switch, *door = new Switch;
    QLabel *door_says = nullptr;
    QLabel *lending = nullptr;
    Hint *why_help = new Hint(T("What is this?", "O que é isto?"), meet_text()), *why_relay = new Hint(T("What is this?", "O que é isto?"), relay_text()), *why_door = new Hint(T("What is this?", "O que é isto?"), door_text());
    QWidget *most_row = new QWidget;
    Choice *most = new Choice;
    Pick *proto = new Pick({"TCP + UDP", "TCP", "UDP"});
    QListWidget *list = new QListWidget;
    QLabel *msg = label("", look::trouble), *net = label("", look::faint, .92);
    QPushButton *add = button(T("Allow", "Liberar")), *del = button(T("Remove", "Remover"));
    QWidget *ports = new QWidget;
    Updater *u;
    QPushButton *picture = button(T("Profile photo", "Foto do perfil"), false, true);
    QLabel *upstate = label("", look::faint, .93);
    QPushButton *look_now = button(T("Check now", "Verificar"));
    Switch *asks = new Switch, *embeds = new Switch, *downloads = new Switch;
    QLabel *where = label("", look::faint, .93);
    QPushButton *move_it = button(T("Change…", "Mudar…"));
    Switch *ding = new Switch, *rings = new Switch, *arrives = new Switch, *arrival = new Switch, *joins = new Switch;
    std::unique_ptr<Chime> sample;
    QLabel *unnamed = label("", look::trouble);
    QPushButton *github = button("GitHub"), *gitlab = button("GitLab");
    QTabWidget *tabs = new QTabWidget;
    QWidget *pages[Pages] = {new QWidget, new QWidget, new QWidget, new QWidget, new QWidget, new QWidget};
    // "25565 7777 - 7780; 80" as the service wants it: "25565,7777-7780,80"
    static QString ports_of(QString t)
    {
        static const QRegularExpression dash("\\s*[-\u2013]\\s*"), gap("[\\s,;]+");
        return t.replace(dash, "-").split(gap, Qt::SkipEmptyParts).join(',');
    }
    static QString lends(int n)
    {
        return n ? T("Friends using your Internet now: ", "Amigos usando sua internet agora: ") + QString::number(n)
                 : T("For friends who cannot connect directly. Uses your Internet.", "Para amigos que não se conectam direto. Usa a sua internet.");
    }
    static QString part(const QString &t, const QString &s) { return "<p style='margin:5px 3px'><b>" + t + "</b><br>" + s + "</p>"; }
    static QString meet_text()
    {
        return "<table width='350'><tr><td>" +
            part(T("What it does", "O que faz"), T("When two friends of the same network look for each other, your PC tells one that the other is there, and both try at the same moment. Then they connect directly, without you.",
                 "Quando dois amigos da mesma rede se procuram, o seu PC avisa um que o outro está ali, e os dois tentam no mesmo instante. Depois eles se conectam direto, sem você.")) +
            part(T("What it uses", "O que usa"), T("Almost nothing: a few small messages. Their games, calls and files do not pass through your PC.",
                 "Quase nada: algumas mensagens pequenas. Os jogos, as chamadas e os arquivos deles não passam pelo seu PC.")) +
            part(T("Is it safe?", "É seguro?"), T("Yes. It opens nothing on your PC or in your home.", "Sim. Não abre nada no seu PC nem na sua casa.")) + "</td></tr></table>";
    }
    static QString relay_text()
    {
        return "<table width='350'><tr><td>" +
            part(T("When it is used", "Quando é usado"), T("Only at the very end, when no direct way opened. Elo goes on looking for one while your PC helps. When it opens, your PC is out of it. If a relay in use drops, Elo comes back to it sooner, after a short new try.",
                 "Só no fim de tudo, quando nenhum caminho direto abriu. O Elo continua procurando um enquanto o seu PC ajuda. Quando ele abre, o seu PC sai do meio. Se um relay em uso cair, o Elo volta a ele mais cedo, depois de uma nova tentativa curta.")) +
            part(T("What it uses", "O que usa"), T("Your download and your upload, for all that the two send to each other. You can set a limit.",
                 "O seu download e o seu upload, para tudo que os dois trocarem. Você pode pôr um limite.")) +
            part(T("Is it safe?", "É seguro?"), T("Yes. What passes is encrypted from one friend to the other, and your PC does not have the key. You only see who talks to whom and how much.",
                 "Sim. O que passa vai criptografado de um amigo ao outro, e o seu PC não tem a chave. Você só vê quem fala com quem e quanto.")) + "</td></tr></table>";
    }
    static QString door_text()
    {
        return "<table width='350'><tr><td>" +
            part(T("What it does", "O que faz"), T("Elo asks your router to open one port for it. Friends then reach this PC directly, also when their own router makes it hard.",
                 "O Elo pede ao seu roteador para abrir uma porta para ele. Assim os amigos chegam direto a este PC, mesmo quando o roteador deles dificulta.")) +
            part(T("What it needs", "Do que precisa"), T("A router with UPnP, NAT-PMP or PCP turned on. If it refuses, Elo goes on without it and tries the other ways.",
                 "Um roteador com UPnP, NAT-PMP ou PCP ligado. Se ele recusar, o Elo segue sem isso e tenta os outros caminhos.")) +
            part(T("Is it safe?", "É seguro?"), T("Yes. It is one UDP port, only for Elo, and your other programs stay closed. The router closes it when Elo ends or you turn this off.",
                 "Sim. É uma porta UDP, só para o Elo, e os seus outros programas continuam fechados. O roteador fecha a porta quando o Elo termina ou você desliga isto.")) + "</td></tr></table>";
    }
    // Nothing goes over the Internet of a person who did not read this and accept.
    void ask_relay()
    {
        auto *q = new SureDialog(this, relay_name(), T("Lend your Internet to friends?", "Emprestar a sua internet aos amigos?"),
            T("If two people in your networks cannot connect directly (P2P), what they send to each other will go through YOUR INTERNET. It uses your download and upload, and can slow down your games and calls.\n\nYou cannot read what they send, and they get no access to your PC through this. You can turn it off at any time.",
              "Se duas pessoas das suas redes não conseguirem se conectar direto (P2P), o que elas trocarem vai passar pela SUA INTERNET. Isso usa o seu download e upload, e pode deixar seus jogos e chamadas mais lentos.\n\nVocê não consegue ler o que elas mandam, e isso não dá a elas acesso ao seu PC. Você pode desligar quando quiser."),
            T("Accept", "Aceitar"), [this] { go("relay 1"); }, T("Deny", "Recusar"));
        q->setAttribute(Qt::WA_DeleteOnClose), q->setModal(true), q->open();
    }
    static QString relay_name() { return T("Use my connection as a relay", "Usar minha conexão como relay"); }
    void toggle_downloads()
    {
        const QString id = s->now["id"].toString();
        if (id.isEmpty()) return;
        if (downloads->isChecked()) {
            Chats::file().setValue("files/autoSince", 0);
            downloads->set(false);
            return;
        }
        auto *q = new SureDialog(this, downloads->accessibleName(), T("Enable automatic downloads?", "Ativar downloads automáticos?"),
            T("Elo will automatically download files from all private chats and groups without warning you or asking first, even when Elo is in the tray.\n\nFiles may be unsafe or fill up your disk. Only enable this if you trust everyone in your networks.",
              "O Elo vai baixar automaticamente os arquivos de todas as conversas privadas e grupos, sem avisar antes nem pedir sua confirmação, mesmo quando estiver na bandeja.\n\nOs arquivos podem ser perigosos ou encher o disco. Só ative se confiar em todos nas suas redes."),
            T("Enable", "Ativar"), [this, id] {
                if (s->now["id"].toString() != id) return;
                Chats::file().setValue("files/autoFor", id);
                Chats::file().setValue("files/autoSince", QDateTime::currentMSecsSinceEpoch());
                downloads->set(true);
            });
        q->setAttribute(Qt::WA_DeleteOnClose), q->setModal(true), q->open();
    }
    static QHBoxLayout *option(const QString &t, const QString &sub, QWidget *w)
    {
        auto *h = new QHBoxLayout;
        auto *l = new QVBoxLayout;
        l->setSpacing(2), l->addWidget(label(t, look::text, 1, true)), l->addWidget(label(sub, look::soft, .93));
        h->setSpacing(14), h->addLayout(l, 1), h->addWidget(w, 0, Qt::AlignVCenter);
        return h;
    }
    static QString doors(const QString &d) // what the router did
    {
        return d == "open" ? T("Open. Friends get to this PC directly.", "Aberta. Os amigos chegam direto a este PC.")
             : d == "inside" ? T("Open, but there is another router before the Internet, maybe of your provider.", "Aberta, mas há outro roteador antes da Internet, talvez da operadora.")
             : d == "refused" ? T("The router refused. Look for UPnP in its settings.", "O roteador recusou. Procure por UPnP nas configurações dele.")
             : d == "silent" ? T("The router did not answer. UPnP may be off there.", "O roteador não respondeu. O UPnP pode estar desligado nele.")
             : d == "public" ? T("Not needed: this PC has a public IPv4.", "Não precisa: este PC tem um IPv4 público.")
             : d == "off" ? T("Off, Elo asks nothing of the router.", "Desligado, o Elo não pede nada ao roteador.")
             : T("Helps friends to get to this PC directly.", "Ajuda os amigos a chegar direto a este PC.");
    }
    Settings(Service *sv, Updater *up, QWidget *p) : QDialog(p), s(sv), u(up)
    {
        setWindowTitle(T("Settings", "Configurações"));
        auto *all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0), all->addWidget(tabs), tabs->tabBar()->setDrawBase(false), tabs->setUsesScrollButtons(false);
        QVBoxLayout *v[Pages];
        const QString titles[] = {T("General", "Geral"), T("Alerts", "Avisos"), T("Network", "Rede"), "P2P", "Plugins", T("About", "Sobre")};
        for (int i = 0; i < Pages; i++) {
            auto *roll = new QScrollArea; // only rolls on a very small screen
            roll->setWidget(pages[i]), roll->setWidgetResizable(true), roll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff), roll->setFocusPolicy(Qt::NoFocus);
            roll->viewport()->setAutoFillBackground(false), pages[i]->setAutoFillBackground(false);
            v[i] = new QVBoxLayout(pages[i]), v[i]->setContentsMargins(18, 16, 18, 18), v[i]->setSpacing(12);
            tabs->addTab(roll, titles[i]);
        }
        auto *a = new Card, *b = new Card, *c = new Card;
        auto *profile = new QHBoxLayout;
        profile->addWidget(label(T("Your name", "Seu nome"), look::text, 1, true), 1), profile->addWidget(picture);
        a->in->addLayout(profile), a->in->addWidget(name), a->in->addWidget(unnamed), unnamed->hide();
        connect(picture, &QPushButton::clicked, this, [this] { PhotoDialog::edit(s, this); });
        name->setMaxLength(32);
        b->in->addLayout(option(T("Protect this PC", "Proteger este PC"), T("Friends reach only the ports in this list. Off, they reach everything.", "Os amigos alcançam só as portas desta lista. Desligado, alcançam tudo."), guard));
        auto *pv = new QVBoxLayout(ports);
        pv->setContentsMargins(0, 6, 0, 0), pv->setSpacing(8);
        auto *ph = new QHBoxLayout;
        ph->setSpacing(8), port->setPlaceholderText("25565, 7777-7780"), port->setMaxLength(300);
        ph->addWidget(port, 1), ph->addWidget(add);
        list->setFixedHeight(74);
        auto *pl = new QHBoxLayout;
        pl->setSpacing(8), pl->addWidget(list, 1), pl->addWidget(del, 0, Qt::AlignTop);
        pv->addWidget(proto), pv->addLayout(ph), pv->addWidget(msg), msg->hide(), pv->addLayout(pl);
        b->in->addWidget(ports);
        c->in->addLayout(option(T("Games on the network", "Jogos na rede"), T("Games find matches of friends by themselves.", "Os jogos acham sozinhos as partidas dos amigos."), lan));
        downloads->setAccessibleName(T("Auto-download files", "Baixar arquivos automaticamente"));
        c->in->addSpacing(4);
        c->in->addLayout(option(downloads->accessibleName(), T("Save files from all chats and groups without asking.", "Salva arquivos de todas as conversas e grupos sem perguntar."), downloads));
        connect(downloads, &QAbstractButton::clicked, this, &Settings::toggle_downloads);
        auto *k = new Card;
        auto asked = [](QVBoxLayout *to, const QString &t, const QString &sub, Hint *why, Switch *w) { // with a question mark beside the name
            auto *h = option(t, sub, w);
            auto *l = static_cast<QVBoxLayout *>(h->itemAt(0)->layout());
            auto *n = l->itemAt(0)->widget();
            auto *line = new QHBoxLayout;
            static_cast<QLabel *>(n)->setWordWrap(false), l->removeWidget(n);
            line->setSpacing(5), line->addWidget(n), line->addWidget(why, 0, Qt::AlignVCenter), line->addStretch(), l->insertLayout(0, line);
            to->addLayout(h), w->setAccessibleName(t);
            return qobject_cast<QLabel *>(l->itemAt(1)->widget());
        };
        asked(k->in, T("Help friends connect", "Ajudar amigos a se conectar"), T("Your PC tells two friends where to meet. They connect directly.", "Seu PC diz a dois amigos onde se encontrar. Eles se conectam direto."), why_help, help);
        k->in->addSpacing(4);
        lending = asked(k->in, relay_name(), lends(0), why_relay, relay);
        auto *kl = new QHBoxLayout(most_row);
        kl->setContentsMargins(0, 2, 0, 0), kl->addWidget(label(T("Limit", "Limite"), look::soft, .95), 1), kl->addWidget(most), k->in->addWidget(most_row), most_row->hide();
        for (int m : {0, 5, 10, 25, 50, 100}) most->addItem(m ? T("Up to ", "Até ") + QString::number(m) + " Mbit/s" : T("No limit", "Sem limite"), m);
        most->setAccessibleName(T("Most that friends may use of your Internet", "Máximo que os amigos podem usar da sua internet")), most->setToolTip(most->accessibleName());
        auto *d = new Card;
        d->in->addLayout(option(T("Updates", "Atualizações"), T("To connect, all friends need the newest version. Elo looks for it by itself.", "Para se conectar, todos precisam da versão mais nova. O Elo procura sozinho."), look_now));
        d->in->addWidget(upstate);
        auto *e = new Card;
        e->in->addLayout(option(T("Ask where to save", "Perguntar onde salvar"), T("When you click Accept. Automatic downloads always go here.", "Ao clicar em Aceitar. Downloads automáticos sempre vão para esta pasta."), asks));
        auto *fh = new QHBoxLayout;
        fh->setSpacing(8), fh->addWidget(where, 1), fh->addWidget(move_it), e->in->addLayout(fh);
        where->setWordWrap(false), where->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        e->in->addSpacing(4), e->in->addLayout(option(T("Show media in the chat", "Mostrar mídia no chat"), T("Pictures, videos and sound of the files you accepted.", "Imagens, vídeos e sons dos arquivos que você aceitou."), embeds)), embeds->setAccessibleName(T("Show media in the chat", "Mostrar mídia no chat"));
        connect(embeds, &QAbstractButton::clicked, this, [this] { Chats::file().setValue("media/show", !embeds->isChecked()), embeds->set(show_media()), emit s->changed(); });
        auto *r = new Card;
        door_says = asked(r->in, T("Open a port in the router", "Abrir uma porta no roteador"), doors(""), why_door, door);
        connect(door, &QAbstractButton::clicked, this, [this] { go(door->isChecked() ? "router 0" : "router 1"); });
        auto *f = new Card, *f2 = new Card, *f3 = new Card;
        auto alert = [](Card *k, const QString &t, const QString &sub, Switch *w) { if (k->in->count()) k->in->addSpacing(4); k->in->addLayout(option(t, sub, w)), w->setAccessibleName(t); };
        alert(f, T("Friend online", "Amigo online"), T("A notice when somebody of the network connects.", "Mostra um aviso quando alguém da rede se conecta."), arrives);
        alert(f, T("Friend online sound", "Som de amigo online"), T("Something short, together with the notice.", "Um toque curto, junto com o aviso."), arrival);
        alert(f2, T("Somebody joined the call", "Alguém entrou na chamada"), T("Sound and notice with the name of who joined the group.", "Som e aviso com o nome de quem entrou no grupo."), joins);
        alert(f2, T("Call sound", "Som de chamada"), T("While somebody calls you, and while you call.", "Enquanto alguém liga para você, e enquanto você liga."), rings);
        alert(f3, T("Message sound", "Som de mensagem"), T("When a friend writes, or offers a file or the screen.", "Quando um amigo escreve, ou oferece um arquivo ou a tela."), ding);
        connect(arrives, &QAbstractButton::clicked, this, [this] { go(arrives->isChecked() ? "tell online 0" : "tell online 1"); });
        connect(joins, &QAbstractButton::clicked, this, [this] {
            bool on = !joins->isChecked();
            go(on ? "tell joined 1" : "tell joined 0"), sample.reset();
#ifndef ELO_TEST
            if (on) sample = std::make_unique<Chime>(), sample->start(Chime::Joined, false, sounds::device());
#endif
        });
        for (auto [w, what] : {std::pair{ding, Chime::Message}, std::pair{rings, Chime::Ringing}, std::pair{arrival, Chime::Online}}) {
            w->set(sounds::on(what));
            connect(w, &QAbstractButton::clicked, this, [this, w = w, what = what] { // turned on, it is heard once
                bool on = !w->isChecked();
                sounds::file().setValue(sounds::key(what), on), w->set(on), sample.reset();
#ifndef ELO_TEST
                if (on) sample = std::make_unique<Chime>(), sample->start(what, false, sounds::device());
#endif
            });
        }
        auto *g = new Card, *h = new Card;
        auto *what = new QHBoxLayout, *sites = new QHBoxLayout;
        auto *what_is = new QVBoxLayout;
        what_is->setSpacing(2), what_is->addStretch(), what_is->addWidget(label("Elo", look::text, 1.4, true)), what_is->addWidget(label(T("A private network between friends, with no company in the middle.", "Uma rede privada entre amigos, sem empresa no meio."), look::soft, .93)), what_is->addStretch();
        what->setSpacing(14), what->addWidget(new Logo(52), 0, Qt::AlignVCenter), what->addLayout(what_is, 1), g->in->addLayout(what);
        auto *who = new QVBoxLayout;
        who->setSpacing(2), who->addWidget(label("Kxinha", look::text, 1, true)), who->addWidget(label(T("Creator and owner of the project", "Criador e dono do projeto"), look::soft, .93));
        sites->setSpacing(8), sites->addWidget(github, 1), sites->addWidget(gitlab, 1);
        h->in->addLayout(who), h->in->addSpacing(4), h->in->addLayout(sites);
        for (auto [w, to] : {std::pair{github, "https://github.com/Kxinha"}, std::pair{gitlab, "https://gitlab.com/kxinha"}}) {
            w->setToolTip(to);
            connect(w, &QPushButton::clicked, this, [to = to] { QDesktopServices::openUrl(QUrl(to)); });
        }
        auto *more = label("", look::faint, .92);
        const QString link = "<a style='color:#a6a8b0' href='https://github.com/Kxinha/Elo-VPN%1'>%2</a>";
        more->setTextFormat(Qt::RichText), more->setTextInteractionFlags(Qt::TextBrowserInteraction), more->setOpenExternalLinks(true), more->setAlignment(Qt::AlignHCenter);
        more->setText(link.arg("", T("Source code", "Código fonte")) + "&nbsp; · &nbsp;" + link.arg("/issues", T("Report a problem", "Relatar um problema")) + "&nbsp; · &nbsp;" + link.arg("/blob/main/LICENSE", T("GPL 3 license", "Licença GPL 3")));
        for (QWidget *w : {a, e}) v[General]->addWidget(w);
        for (QWidget *w : std::initializer_list<QWidget *>{r, k, net}) v[Direct]->addWidget(w);
        for (QWidget *w : {f, f2, f3}) v[Alerts]->addWidget(w);
        for (QWidget *w : std::initializer_list<QWidget *>{b, c}) v[Network]->addWidget(w);
        for (QWidget *w : std::initializer_list<QWidget *>{g, h, d, more}) v[About]->addWidget(w);
        if (PluginRun::can()) v[Extra]->addWidget(new PluginsPage(u, s->findChild<VoiceCall *>()), 1);
        else tabs->setTabVisible(Extra, false);
        for (auto *l : v) l->addStretch();
        name->setText(s->now["name"].toString());
        connect(name, &QLineEdit::editingFinished, this, [this] {
            if (!name->text().trimmed().isEmpty() && name->text() != s->now["name"].toString()) go("name " + name->text().trimmed(), {}, unnamed);
        });
        connect(guard, &QAbstractButton::clicked, this, [this] { go(guard->isChecked() ? "open 1" : "open 0"); });
        connect(lan, &QAbstractButton::clicked, this, [this] { go(lan->isChecked() ? "lan 0" : "lan 1"); });
        connect(help, &QAbstractButton::clicked, this, [this] { go(help->isChecked() ? "meet 0" : "meet 1"); });
        connect(relay, &QAbstractButton::clicked, this, [this] { if (relay->isChecked()) go("relay 0"); else ask_relay(); });
        connect(most, &QComboBox::activated, this, [this] { go("relay_max " + most->currentData().toString()); });
        auto allow = [this] {
            QString t = ports_of(port->text());
            port->setFocus();
            if (!t.isEmpty()) go("allow " + QStringList{"both/", "tcp/", "udp/"}[proto->g->checkedId()] + t, [this] { port->clear(); });
        };
        connect(add, &QPushButton::clicked, this, allow);
        connect(port, &QLineEdit::returnPressed, this, allow);
        connect(port, &QLineEdit::textEdited, this, [this] { if (msg->isVisible()) msg->hide(), fit(); });
        auto *key = new QAction(list);
        key->setShortcut(QKeySequence::Delete), key->setShortcutContext(Qt::WidgetShortcut), list->addAction(key);
        connect(key, &QAction::triggered, del, &QPushButton::click);
        connect(del, &QPushButton::clicked, this, [this] { if (auto *i = list->currentItem()) go("deny " + i->data(Qt::UserRole).toString()); });
        connect(list, &QListWidget::itemSelectionChanged, this, [this] { del->setEnabled(!list->selectedItems().isEmpty()); });
        connect(s, &Service::changed, this, &Settings::fill);
        connect(look_now, &QPushButton::clicked, u, &Updater::check);
        connect(u, &Updater::changed, this, &Settings::news);
        connect(asks, &QAbstractButton::clicked, this, [this] { Chats::file().setValue("files/ask", !asks->isChecked()), asks->set(Chats::ask()); });
        connect(move_it, &QPushButton::clicked, this, [this] {
            auto *q = new QFileDialog(this, T("Folder for the files", "Pasta para os arquivos"), Chats::folder());
            q->setAttribute(Qt::WA_DeleteOnClose), q->setFileMode(QFileDialog::Directory), q->setOption(QFileDialog::ShowDirsOnly);
            connect(q, &QFileDialog::fileSelected, this, [this](const QString &to) { Chats::file().setValue("files/folder", to), Chats::file().remove("files/last"), show_folder(); });
            q->open();
        });
        asks->set(Chats::ask()), embeds->set(show_media());
        fill(), resize(400, 10), fit(), show_folder();
        setFocusPolicy(Qt::ClickFocus), setFocus(); // no tab marked before the keyboard is used
    }
    void fit()
    {
        // as tall as the longest tab, so nothing moves when another one opens
        int bar = tabs->tabBar()->sizeHint().height() + 1, h = 0;
        for (int w : {width(), width() - 9}) { // the second time with the scroll bar
            h = bar;
            for (QWidget *p : pages) p->resize(w, p->height()), fit_to(p), h = qMax(h, bar + p->minimumHeight());
            if (h <= fits(this, h)) break;
        }
        setMinimumHeight(fits(this, h)), resize(width(), fits(this, h)), stay(this);
    }
    void show_folder()
    {
        QString d = QDir::toNativeSeparators(Chats::folder());
        if (d.startsWith(QDir::homePath() + "/")) d.replace(0, QDir::homePath().size(), "~");
        where->setToolTip(Chats::folder()), where->setText(where->fontMetrics().elidedText(d, Qt::ElideMiddle, qMax(120, width() - 80 - move_it->sizeHint().width())));
    }
    void go(const QString &c, std::function<void()> ok = {}, QLabel *tell = nullptr)
    {
        s->send(c, [w = QPointer<Settings>(this), ok, tell = tell ? tell : msg](const QString &e) {
            if (!w) return;
            tell->setText(e.isEmpty() ? QString() : problem(e)), tell->setVisible(!e.isEmpty()), w->fit();
            if (e.isEmpty() && ok) ok();
        });
    }
    void news()
    {
        auto st = u->state;
        upstate->setText(T("Version ", "Versão ") + ELO_VERSION + (s->now["official"].toBool() ? T(", official", ", oficial") : T(", not an official package", ", não é um pacote oficial"))
                         + (st == Updater::Checking ? T("  ·  checking…", "  ·  verificando…") : st == Updater::Latest ? T("  ·  the newest", "  ·  a mais nova") : st == Updater::Unreachable ? T("  ·  no answer from the sites", "  ·  os sites não responderam") : QString()));
        look_now->setEnabled(st != Updater::Checking);
    }
    void fill()
    {
        const QJsonObject &o = s->now;
        news(), picture->setEnabled(o.contains("photo"));
        guard->set(!o["open"].toBool()), ports->setEnabled(guard->isChecked()), lan->set(o["lan"].toBool());
        downloads->setEnabled(!o["id"].toString().isEmpty()), downloads->set(Chats::auto_since(o["id"].toString()) > 0);
        help->set(o["meet"].toBool()), help->setEnabled(o.contains("meet"));
        relay->set(o["carry"].toBool()), relay->setEnabled(o.contains("meet"));
        if (int m = o["carry_max"].toInt(); m != most->currentData().toInt()) {
            if (most->findData(m) < 0) most->addItem(T("Up to ", "Até ") + QString::number(m) + " Mbit/s", m); // set in a terminal
            most->setCurrentIndex(most->findData(m));
        }
        if (relay->isChecked() == most_row->isHidden()) most_row->setVisible(relay->isChecked()), isVisible() ? fit() : void();
        const QJsonObject way = o["router"].toObject();
        door->set(way["want"].toBool()), door->setEnabled(o.contains("router"));
        if (QString t = doors(way["door"].toString()); t != door_says->text()) door_says->setText(t), isVisible() ? fit() : void();
        const QJsonObject tell = o["tell"].toObject();
        arrives->set(tell["online"].toBool()), joins->set(tell["joined"].toBool()), arrives->setEnabled(o.contains("tell")), joins->setEnabled(o.contains("tell"));
        if (QString t = lends(o["carrying"].toInt()); t != lending->text()) lending->setText(t), isVisible() ? fit() : void();
        QStringList l;
        for (const auto &a : o["allow"].toArray()) l << a.toString();
        if (l != list->property("have").toStringList() || !list->property("have").isValid()) {
            list->setProperty("have", l), list->clear();
            for (const QString &a : l) (new QListWidgetItem((a.startsWith("both") ? QString("TCP + UDP") : a.section('/', 0, 0).toUpper()) + "   " + a.section('/', 1), list))->setData(Qt::UserRole, a);
            del->setEnabled(false);
        }
        QStringList n;
        if (o["ready"].toBool()) {
            n << (o["v6"].toBool() ? "IPv6" : T("no IPv6", "sem IPv6"));
            QString nat = o["nat"].toString(), m = way.isEmpty() ? o["map"].toString() : way["door"] == "open" ? "open" : "";
            n << (!o["udp"].toBool() ? T("UDP blocked", "UDP bloqueado") : nat == "hard" ? T("hard NAT", "NAT difícil") : nat == "none" ? T("public IPv4", "IPv4 público") : T("easy NAT", "NAT fácil"));
            if (!m.isEmpty()) n << T("port opened by the router", "porta aberta pelo roteador");
            n << T("port ", "porta ") + QString::number(o["port"].toInt());
        }
        QString line = n.isEmpty() ? QString() : T("Your network: ", "Sua rede: ") + n.join("  ·  ");
        if (line != net->text()) net->setText(line), isVisible() ? fit() : void(); // it may take one more line
    }
};

class Window : public QWidget {
    Q_OBJECT
public:
    Service *s;
    Updater *u = new Updater(this);
    Chats *chats;
    QStackedLayout *pages = new QStackedLayout(this);
    QWidget *home = new QWidget;
    UpdatePage *update; // this version is over: then it is all there is
    Avatar *avatar = new Avatar(32, true);
    Switch *power = new Switch;
    QLabel *name = label("", look::soft), *ip = label("", look::text, 1.65, true), *ip6 = label("", look::soft, .95), *state = label("", look::faint, .95), *empty_title = label("", look::text, 1.15, true), *empty_text = label("", look::soft);
    Glyph *copyip = new Glyph(Glyph::Copy, T("Copy my address", "Copiar meu endereço")), *copyip6 = new Glyph(Glyph::Copy, T("Copy my IPv6 address", "Copiar meu endereço IPv6")), *gear = new Glyph(Glyph::Tune, T("Settings", "Configurações"));
    QPushButton *create = button(T("New network", "Nova rede"), true), *join = button(T("Join", "Entrar"));
    QTreeWidget *tree = new QTreeWidget;
    QWidget *empty = new QWidget;
    Toast *toast;
    QString full_name, shape;
    QSet<QString> closed;
    Window()
    {
        s = new Service(this), chats = new Chats(s), Plugins::all().join(s);
        setWindowTitle("Elo");
#ifndef Q_OS_WIN // there it comes with the program
        setWindowIcon(QIcon::fromTheme("elo-vpn"));
#endif
        setMinimumSize(310, 400);
        resize(360, fits(this, 580));
        auto *v = new QVBoxLayout(home);
        v->setContentsMargins(0, 0, 0, 0), v->setSpacing(0);
        pages->addWidget(home), pages->addWidget(update = new UpdatePage(s, u));
        connect(s, &Service::look, u, &Updater::check);
        connect(s, &Service::changed, this, [this] { update->since.start(), turn(); });
        connect(u, &Updater::changed, this, &Window::turn);

        auto *g = new QGridLayout;
        g->setContentsMargins(22, 16, 18, 18), g->setHorizontalSpacing(6), g->setVerticalSpacing(1);
        for (QLabel *l : {name, ip, ip6, state}) l->setWordWrap(false);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred), state->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        ip->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *ih = new QHBoxLayout;
        ih->setSpacing(4), ih->addWidget(ip), ih->addWidget(copyip), ih->addStretch();
        auto *profile = new QHBoxLayout;
        profile->setSpacing(9), profile->addWidget(avatar), profile->addWidget(name, 1);
        g->addLayout(profile, 0, 0), g->addWidget(gear, 0, 1, Qt::AlignRight);
        g->setRowMinimumHeight(0, 38);
        connect(avatar, &QAbstractButton::clicked, this, [this] { PhotoDialog::edit(s, this); });
        connect(s, &Service::photoReady, this, [this] { avatar->showPeer(s, s->now), tree->viewport()->update(); });
        g->addLayout(ih, 1, 0), g->addWidget(power, 1, 1, Qt::AlignRight | Qt::AlignVCenter);
        ip6->setTextInteractionFlags(Qt::TextSelectableByMouse), copyip6->setFixedSize(26, 22);
        auto *ih6 = new QHBoxLayout;
        ih6->setSpacing(4), ih6->addWidget(ip6), ih6->addWidget(copyip6), ih6->addStretch();
        g->addLayout(ih6, 2, 0, 1, 2);
        g->addWidget(state, 3, 0, 1, 2), g->setColumnStretch(0, 1);
        v->addLayout(g);

        auto *callBar = button("", false, true);
        auto *row = new QHBoxLayout;
        row->setContentsMargins(14, 0, 14, 6);
        row->addWidget(callBar), v->addLayout(row), callBar->hide();
        callBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *voice = chats->voice;
        connect(voice, &VoiceCall::changed, this, [this, callBar, voice] {
            callBar->setVisible(voice->busy());
            if (!voice->busy()) return;
            QString who = chats->named(voice->peer);
            QString text = voice->live() ? T("Return to call", "Voltar à chamada") + "  " + voice->summary() : voice->summary();
            QString caption = text + "  ·  " + callBar->fontMetrics().elidedText(who, Qt::ElideRight,
                qMax(46, width() - 90 - callBar->fontMetrics().horizontalAdvance(text)));
            callBar->setText(caption.replace("&", "&&"));
        });
        connect(callBar, &QAbstractButton::clicked, this, [this, voice] { if (voice->busy()) chats->show(voice->peer); });
        auto *shareBar = button("", false, true);
        auto *share_row = new QHBoxLayout;
        share_row->setContentsMargins(14, 0, 14, 6), share_row->addWidget(shareBar), v->addLayout(share_row), shareBar->hide();
        shareBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred), shareBar->setObjectName("sharing");
        connect(s, &Service::changed, this, [this, shareBar] {
            shareBar->setVisible(chats->mine || chats->serving);
            if (!chats->mine && !chats->serving) return;
            QString text = (chats->serving ? T("Using this PC", "Usando este PC") : T("Sharing your screen", "Compartilhando sua tela")) + "  ·  ";
            shareBar->setText(text.replace("&", "&&") + shareBar->fontMetrics().elidedText(chats->named(chats->serving ? chats->serving->peer : chats->mine->peer), Qt::ElideRight, qMax(46, width() - 60 - shareBar->fontMetrics().horizontalAdvance(text))).replace("&", "&&"));
        });
        connect(shareBar, &QAbstractButton::clicked, this, [this] { if (chats->serving) chats->show(chats->serving->peer); else if (chats->mine) chats->show(chats->mine->peer); });
        tree->setHeaderHidden(true), tree->setRootIsDecorated(false), tree->setIndentation(0), tree->setFrameShape(QFrame::NoFrame);
        auto *look_of = new Lines(tree);
        look_of->service = s, look_of->tree = tree;
        look_of->chat = [this](const QString &id) { chats->show(id); };
        tree->viewport()->installEventFilter(look_of), tree->setItemDelegate(look_of), tree->setMouseTracking(true), tree->setExpandsOnDoubleClick(false);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff), tree->setContextMenuPolicy(Qt::CustomContextMenu);
        tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        tree->viewport()->setAutoFillBackground(false);
        v->addWidget(tree, 1);
        auto *ev = new QVBoxLayout(empty);
        ev->setContentsMargins(40, 0, 40, 20), ev->setSpacing(6);
        empty_title->setAlignment(Qt::AlignCenter), empty_text->setAlignment(Qt::AlignCenter);
        ev->addStretch(), ev->addWidget(empty_title), ev->addWidget(empty_text), ev->addStretch();
        v->addWidget(empty, 1);

        auto *bottom = new QHBoxLayout;
        bottom->setContentsMargins(14, 12, 14, 14), bottom->setSpacing(8);
        for (QPushButton *b : {create, join}) b->setMinimumHeight(40), bottom->addWidget(b, 1);
        v->addLayout(bottom);
        toast = new Toast(this);
        setFocusPolicy(Qt::ClickFocus), setFocus();

        connect(s, &Service::changed, this, &Window::fill);
        connect(power, &QAbstractButton::clicked, this, [this] {
            s->send(power->isChecked() ? "off" : "on", [this](const QString &e) { if (!e.isEmpty() && e != "network") toast->say(problem(e), true); });
        });
        connect(copyip, &QAbstractButton::clicked, this, [this] { copied(ip->text()); });
        connect(copyip6, &QAbstractButton::clicked, this, [this] { copied(ip6->text()); });
        connect(gear, &QAbstractButton::clicked, this, [this] { show_dialog(new Settings(s, u, this)); });
        connect(create, &QPushButton::clicked, this, &Window::new_net);
        connect(join, &QPushButton::clicked, this, [this] { show_dialog(new JoinDialog(s, this)); });
        look_of->call = [this](const QString &id) { chats->show(id); if (!chats->voice->busy()) chats->voice->join(id); };
        connect(tree, &QTreeWidget::itemClicked, this, [look_of](QTreeWidgetItem *i) { if (i->data(0, Kind) == KNet && !(look_of->pressed.isValid() && look_of->pressed.elapsed() < 600)) i->setExpanded(!i->isExpanded()); });
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this, look_of](QTreeWidgetItem *i) { if (i->data(0, Kind) == KPeer && !(look_of->pressed.isValid() && look_of->pressed.elapsed() < 600)) chats->show(i->data(0, Data).toJsonObject()["id"].toString()); });
        connect(tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *i) { closed << i->data(0, Data).toJsonObject()["id"].toString(); });
        connect(tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *i) { closed.remove(i->data(0, Data).toJsonObject()["id"].toString()); });
        connect(tree, &QWidget::customContextMenuRequested, this, &Window::menu);
        fill();
    }
    void turn() // to the update and back
    {
        bool now = update->needed();
        if (now == (pages->currentWidget() == home)) {
            if (now) for (auto *d : findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) d->close();
            pages->setCurrentWidget(now ? static_cast<QWidget *>(update) : home);
        }
        if (now) update->fill();
    }
    void copied(const QString &t) { copy_text(t), toast->say(T("Address copied", "Endereço copiado")); }
    void show_dialog(QDialog *d) { d->setAttribute(Qt::WA_DeleteOnClose), d->setModal(true), d->open(); }
    void order(const QString &c)
    {
        s->send(c, [this](const QString &e) { if (!e.isEmpty()) toast->say(problem(e), true); });
    }
    void new_net()
    {
        show_dialog(new NameDialog(this, T("New network", "Nova rede"), T("Your friends see this name.", "Seus amigos veem este nome."), {}, T("Create", "Criar"), [this](const QString &t) {
            QSet<QString> had;
            for (const auto &n : s->now["nets"].toArray()) had << n.toObject()["id"].toString();
            s->send("create " + t, [this, had](const QString &e) {
                if (!e.isEmpty()) return toast->say(problem(e), true);
                // the next news from the service brings the new network: go on to the invitation
                auto *c = new QMetaObject::Connection;
                *c = connect(s, &Service::changed, this, [this, had, c] {
                    for (const auto &n : s->now["nets"].toArray())
                        if (QString id = n.toObject()["id"].toString(); !had.contains(id)) {
                            disconnect(*c), delete c;
                            show_dialog(new InviteDialog(s, this, id));
                            return;
                        }
                });
            });
        }));
    }
    void sure(const QString &title, const QString &q, const QString &more, const QString &yes, const QString &cmd)
    {
        show_dialog(new SureDialog(this, title, q, more, yes, [this, cmd] { order(cmd); }));
    }
    // The networks in the order that the person gave them, on this PC only. One
    // that is not in it yet, new or never moved, comes after the others.
    static QSettings &file() { static QSettings f("elo", "elo"); return f; }
    static QJsonArray ordered(const QJsonArray &nets)
    {
        const QStringList order = file().value("nets/order").toStringList();
        QList<QJsonObject> l;
        for (const auto &n : nets) l << n.toObject();
        auto place = [&](const QJsonObject &n) { qsizetype i = order.indexOf(n["id"].toString()); return i < 0 ? order.size() : i; };
        std::stable_sort(l.begin(), l.end(), [&](const QJsonObject &a, const QJsonObject &b) { return place(a) < place(b); });
        QJsonArray out;
        for (const QJsonObject &n : l) out << n;
        return out;
    }
    void shift(const QString &id, int by)
    {
        QStringList l;
        for (const auto &n : ordered(s->now["nets"].toArray())) l << n.toObject()["id"].toString();
        qsizetype from = l.indexOf(id), to = from + by;
        if (from < 0 || to < 0 || to >= l.size()) return;
        l.move(from, to), file().setValue("nets/order", l), fill();
        for (int i = 0; i < tree->topLevelItemCount(); i++)
            if (auto *t = tree->topLevelItem(i); t->data(0, Data).toJsonObject()["id"] == id) tree->setCurrentItem(t), tree->scrollToItem(t);
    }
    void menu(const QPoint &at)
    {
        QTreeWidgetItem *i = tree->itemAt(at);
        if (!i) return;
        QMenu m;
        m.setWindowFlag(Qt::FramelessWindowHint), m.setAttribute(Qt::WA_TranslucentBackground); // round corners
        QJsonObject d = i->data(0, Data).toJsonObject();
        QString id = d["id"].toString(), nm = d["name"].toString();
        auto act = [&](const QString &t, std::function<void()> f) { connect(m.addAction(t), &QAction::triggered, this, f); };
        if (i->data(0, Kind) == KNet) {
            if (Lines::gathers(d)) {
                act(T("Group chat…", "Conversa do grupo…"), [=, this] { chats->show(id); });
                if (!chats->voice->busy() && d["group"].toObject()["can"].toInt()) act(Lines::calls(d) ? T("Join the call", "Entrar na chamada") : T("Call the group", "Ligar para o grupo"), [=, this] { chats->show(id), chats->voice->join(id); });
                m.addSeparator();
            }
            if (int n = tree->topLevelItemCount(), here = tree->indexOfTopLevelItem(i); n > 1) {
                act(T("Move up", "Subir"), [=, this] { shift(id, -1); }), m.actions().constLast()->setEnabled(here > 0);
                act(T("Move down", "Descer"), [=, this] { shift(id, 1); }), m.actions().constLast()->setEnabled(here < n - 1);
                m.addSeparator();
            }
            if (d["state"] == "member") {
                bool mute = d["mute"].toBool();
                act(mute ? T("Turn on notices", "Ligar avisos") : T("Turn off notices", "Desligar avisos"), [=, this] { order("mute " + id + (mute ? " 0" : " 1")); });
                m.addSeparator();
            }
            if (d["mine"].toBool()) {
                act(T("Invite friends…", "Convidar amigos…"), [=, this] { show_dialog(new InviteDialog(s, this, id)); });
                act(T("Rename…", "Renomear…"), [=, this] { show_dialog(new NameDialog(this, T("Rename network", "Renomear rede"), T("The new name reaches all members.", "O nome novo chega a todos os membros."), nm, T("Rename", "Renomear"), [=, this](const QString &t) { order("rename " + id + " " + t); })); });
                act(T("Cancel sent invitations", "Cancelar convites enviados"), [=, this] { order("reinvite " + id), toast->say(T("Invitations sent before no longer work", "Os convites já enviados não valem mais")); });
                m.addSeparator();
                act(T("Delete network…", "Apagar rede…"), [=, this] { sure(T("Delete network", "Apagar rede"), T("Delete ", "Apagar ") + nm + "?", T("It ends for all members.", "Ela acaba para todos os membros."), T("Delete", "Apagar"), "leave " + id); });
            } else if (d["state"] == "joining") {
                act(T("Follow the request…", "Acompanhar o pedido…"), [=, this] { show_dialog(new JoinDialog(s, this, id)); });
                act(T("Give up joining", "Desistir de entrar"), [=, this] { order("leave " + id); });
            } else if (d["state"] == "out") act(T("Remove from the list", "Tirar da lista"), [=, this] { order("leave " + id); });
            else act(T("Leave network…", "Sair da rede…"), [=, this] { sure(T("Leave network", "Sair da rede"), T("Leave ", "Sair de ") + nm + "?", T("To come back you will need a new invitation.", "Para voltar, você vai precisar de um novo convite."), T("Leave", "Sair"), "leave " + id); });
        } else if (i->data(0, Kind) == KPeer) {
            QString addr = d["ip"].toString();
            if (d["up"].toBool() && !d["chat"].toBool() && !Lines::news(d)) m.addAction(T("Chat (needs Elo 0.6.0 there)", "Conversar (precisa do Elo 0.6.0 lá)"))->setEnabled(false), m.addSeparator();
            else if (Lines::talks(d)) {
                act(T("Chat…", "Conversar…"), [=, this] { chats->show(id); });
                if (d["up"].toBool()) act(T("Send a file…", "Mandar um arquivo…"), [=, this] { chats->show(id), chats->windows[id]->browse(); });
                if (d["screen"].toBool() && !chats->mine) act(T("Share screen…", "Compartilhar tela…"), [=, this] { chats->show(id), chats->ask_share(id, chats->windows[id]); });
                if (d["remote"].toBool() && !chats->asked(id)) for (bool as : {false, true}) if (!as || d["admin"].toBool()) act(remote::name_of(d, as), [=, this] { chats->show(id), chats->ask_control(id, as); });
                m.addSeparator();
            }
            act(T("Copy address ", "Copiar endereço ") + addr, [=, this] { copied(addr); });
            if (QString six = d["ip6"].toString(); !six.isEmpty()) act(T("Copy address ", "Copiar endereço ") + six, [=, this] { copied(six); });
            if (d["up"].toBool()) act("Ping…", [=, this] { show_dialog(new PingDialog(s, this, id)); });
            if (!d["up"].toBool()) act(T("Try again now", "Tentar de novo agora"), [this] { order("retry"); });
            act(T("Properties…", "Propriedades…"), [=, this] { show_dialog(new FriendDialog(s, this, id, new TrustPage(chats, id))); });
            QJsonObject n = i->parent()->data(0, Data).toJsonObject();
            if (n["mine"].toBool()) {
                m.addSeparator();
                if (!d["up"].toBool() && n["state"] == "member")
                    act(confirm_title(), [this, netId = n["id"].toString(), id] {
                        copy_confirmation(s, netId, id, [w = QPointer<Window>(this)](QString text, bool error) {
                            if (w) w->toast->say(text, error);
                        });
                    });
                act(T("Remove from the network…", "Tirar da rede…"), [=, this] {
                    sure(T("Remove member", "Tirar membro"), T("Remove ", "Tirar ") + nm + "?", T("All members stop talking to this PC, and invitations sent before stop working.", "Todos os membros param de falar com esse PC, e os convites já enviados deixam de valer."),
                         T("Remove", "Tirar"), "kick " + n["id"].toString() + " " + id);
                });
            }
        }
        if (!m.isEmpty()) m.exec(tree->viewport()->mapToGlobal(at));
    }
    static QString details(const QJsonObject &me, const QJsonObject &p)
    {
        if (!p["up"].toBool()) return no_direct(me, p);
        QLocale l;
        QString t = p["via"] == "bridge" ? T("Relay, through the Internet of ", "Relay, pela internet de ") + p["bridge"].toString() + T(", encrypted from end to end", ", criptografado de ponta a ponta") : T("Direct and encrypted from end to end", "Direto e criptografado de ponta a ponta");
        return t + "\n" + T("Received ", "Recebido ") + l.formattedDataSize(qint64(p["rx"].toDouble())) + ", " + T("sent ", "enviado ") + l.formattedDataSize(qint64(p["tx"].toDouble()));
    }
    void fill()
    {
        const QJsonObject &o = s->now;
        bool on = o["on"].toBool();
        QString err = o["error"].toString();
        power->set(on), power->setEnabled(s->alive), power->setToolTip(on ? T("Disconnect", "Desconectar") : T("Connect", "Conectar")), power->setAccessibleName(power->toolTip());
        full_name = s->alive ? o["name"].toString() : "Elo";
        avatar->setVisible(o.contains("photo")), avatar->showPeer(s, o);
        ip->setText(s->alive ? o["ip"].toString() : "—");
        tint(ip, on ? look::text : look::faint);
        ip6->setText(o["ip6"].toString()), ip6->setVisible(!ip6->text().isEmpty()), copyip6->setVisible(ip6->isVisibleTo(this));
        copyip->setVisible(s->alive), gear->setEnabled(s->alive), create->setEnabled(s->alive), join->setEnabled(s->alive);
        int online = 0;
        for (const auto &x : o["peers"].toArray()) online += x.toObject()["up"].toBool();
        bool bad = true;
        QString st_;
        if (!s->alive) st_ = T("Service not running", "Serviço parado");
        else if (!err.isEmpty()) st_ = T("Could not start", "Não conseguiu iniciar");
        else if (on && o["ready"].toBool() && !o["v4"].toBool() && !o["v6"].toBool()) st_ = T("No Internet", "Sem internet");
        else bad = false, st_ = !on ? T("Disconnected", "Desconectado") : !o["ready"].toBool() ? T("Checking your network…", "Verificando sua rede…")
                                : !online ? T("Connected", "Conectado") : online == 1 ? T("1 friend online", "1 amigo online") : QString::number(online) + T(" friends online", " amigos online");
        state->setText(st_), tint(state, bad ? look::trouble : look::faint);
        elide();

        QHash<QString, QJsonObject> peers;
        for (const auto &x : o["peers"].toArray()) {
            QJsonObject p = x.toObject();
            if (!on) p["hint"] = "off";
            peers[p["id"].toString()] = p;
        }
        // lines are made again only when who is there changes, so that a menu
        // or the selection never jumps
        QStringList sh;
        const QJsonArray nets = ordered(o["nets"].toArray());
        for (const auto &x : nets) {
            QJsonObject n = x.toObject();
            sh << n["id"].toString() + n["state"].toString();
            for (const auto &m : n["members"].toArray()) sh << m.toString();
            for (const auto &a : n["asks"].toArray()) sh << "?" + a.toObject()["id"].toString();
        }
        bool again = sh.join(' ') != shape;
        if (again) shape = sh.join(' '), tree->clear();
        int ni = 0;
        for (const auto &x : nets) {
            QJsonObject n = x.toObject();
            QString id = n["id"].toString(), st = n["state"].toString();
            auto *t = again ? new QTreeWidgetItem(tree) : tree->topLevelItem(ni);
            ni++;
            int up = 0, all = int(n["members"].toArray().size());
            for (const auto &m : n["members"].toArray()) up += peers[m.toString()]["up"].toBool();
            n.remove("code");
            n["count"] = st == "member" ? QString("%1/%2").arg(up + on).arg(all + 1) : QString();
            t->setData(0, Kind, KNet), t->setData(0, Data, n);
            if (again && n["mine"].toBool()) {
                auto *w = new QWidget;
                auto *l = new QHBoxLayout(w);
                l->setContentsMargins(0, ni > 1 ? Lines::Gap : 2, Lines::Side + 9, 0), l->addStretch();
                auto *b = new Glyph(Glyph::Plus, T("Invite friends", "Convidar amigos"));
                l->addWidget(b);
                connect(b, &QAbstractButton::clicked, this, [this, id] { show_dialog(new InviteDialog(s, this, id)); });
                tree->setItemWidget(t, 0, w);
            }
            int at = 0, lines = int(n["asks"].toArray().size() + (st == "member" ? qMax(all, 1) : 1));
            auto line = [&](int kind, const QJsonObject &d) {
                auto *c = again ? new QTreeWidgetItem(t) : t->child(at);
                at++;
                c->setData(0, Kind, kind), c->setData(0, Data, d);
                return c;
            };
            auto buttons = [&](QTreeWidgetItem *c, QList<QPair<QString, std::function<void()>>> bs) {
                auto *w = new QWidget;
                auto *l = new QHBoxLayout(w);
                l->setContentsMargins(0, 0, Lines::Side + 14, c->parent()->indexOfChild(c) == lines - 1 ? Lines::Foot : 0), l->setSpacing(4), l->addStretch();
                for (auto &b : bs) {
                    QAbstractButton *q = b.first == "x" ? static_cast<QAbstractButton *>(new Glyph(Glyph::Close, T("Refuse", "Recusar"))) : button(b.first, true, true);
                    connect(q, &QAbstractButton::clicked, this, b.second), l->addWidget(q);
                }
                tree->setItemWidget(c, 0, w);
                QJsonObject d = c->data(0, Data).toJsonObject();
                d["room"] = l->sizeHint().width() - Lines::Side, c->setData(0, Data, d);
            };
            for (const auto &a : n["asks"].toArray()) {
                QJsonObject d = a.toObject();
                QString who = d["id"].toString();
                d["text"] = d["name"].toString() + T(" wants in", " quer entrar");
                if (!again) {
                    d["room"] = t->child(at)->data(0, Data).toJsonObject()["room"];
                    line(KAsk, d); // the photo may have arrived
                    continue;
                }
                buttons(line(KAsk, d),
                        {{T("Accept", "Aceitar"), [this, id, who] { order("admit " + id + " " + who); }}, {"x", [this, id, who] { order("refuse " + id + " " + who); }}});
            }
            if (st == "joining") {
                if (again) buttons(line(KNote, {{"text", T("Waiting to be let in", "Esperando liberarem")}}), {{T("Details…", "Detalhes…"), [this, id] { show_dialog(new JoinDialog(s, this, id)); }}});
            } else if (st == "out") line(KNote, {{"text", T("You are no longer in this network", "Você não está mais nesta rede")}});
            else {
                // who is online first, then by name; the place of each line may change, the lines do not
                QList<QJsonObject> l;
                for (const auto &m : n["members"].toArray()) l << peers[m.toString()];
                std::stable_sort(l.begin(), l.end(), [](const QJsonObject &a, const QJsonObject &b) {
                    if (a["up"].toBool() != b["up"].toBool()) return a["up"].toBool();
                    return a["name"].toString().localeAwareCompare(b["name"].toString()) < 0;
                });
                for (const QJsonObject &p : l) line(KPeer, p)->setToolTip(0, details(o, p));
                if (l.isEmpty() && again) {
                    auto *c = line(KNote, {{"text", T("Nobody here yet", "Ninguém aqui ainda")}});
                    if (n["mine"].toBool()) buttons(c, {{T("Invite", "Convidar"), [this, id] { show_dialog(new InviteDialog(s, this, id)); }}});
                }
            }
            if (again) t->setExpanded(!closed.contains(id));
        }
        bool any = ni && s->alive && err.isEmpty();
        tree->setVisible(any), empty->setVisible(!any);
        empty_title->setText(!s->alive ? T("No answer", "Sem resposta") : !err.isEmpty() ? T("The network could not be created", "A rede não pôde ser criada") : T("Play together, directly", "Joguem juntos, direto"));
        empty_text->setText(!s->alive ? T("The Elo service is not answering. Try closing and opening Elo again.", "O serviço do Elo não está respondendo. Tente fechar e abrir o Elo.")
                            : !err.isEmpty() ? err : T("Create a network and invite your friends, or join one with an invitation.", "Crie uma rede e convide seus amigos, ou entre em uma com um convite."));
    }
    void resizeEvent(QResizeEvent *) override { elide(); }
    void elide() { name->setText(name->fontMetrics().elidedText(full_name, Qt::ElideRight, qMax(60, name->width()))); }
};

#ifndef Q_OS_WIN
static int sig[2];
#endif
#ifndef ELO_TEST
int main(int argc, char **argv)
{
#ifdef Q_OS_WIN
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetCurrentProcessExplicitAppUserModelID(ELO_APP_ID); // one place in the taskbar, with the name of Elo
    WSADATA sockets;
    (void)WSAStartup(MAKEWORD(2, 2), &sockets);
#endif
    if (argc > 2 && !strcmp(argv[1], "--play")) return sounds::play(argv[2]);
    bool files = argc > 1 && !strcmp(argv[1], "--files");
    if (files && Chats::file().value("files/autoSince", 0).toLongLong() <= 0) return 0;
    if (argc > 1 && !strcmp(argv[1], "--look")) { // the icon asks for it when no window is open: which version is the newest one?
        QCoreApplication app(argc, argv);
        Updater u(nullptr);
        QObject::connect(&u, &Updater::told, &app, &QCoreApplication::quit, Qt::QueuedConnection);
        QObject::connect(&u, &Updater::changed, &app, [&u] { if (u.state == Updater::Unreachable) QCoreApplication::quit(); }, Qt::QueuedConnection);
        QTimer::singleShot(0, &u, &Updater::check);
        return app.exec();
    }
    QApplication app(argc, argv);
    QApplication::setApplicationName("elo");
    QApplication::setApplicationDisplayName("Elo");
    QGuiApplication::setDesktopFileName("elo");
    QByteArray l = qgetenv("LC_ALL");
    if (l.isEmpty()) l = qgetenv("LC_MESSAGES");
    if (l.isEmpty()) l = qgetenv("LANG");
#ifdef Q_OS_WIN
    if (l.isEmpty() && PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_PORTUGUESE) l = "pt";
#endif
    pt = l.startsWith("pt");
    look::dress(app);
    Window w;
    // Calls and transfers keep running when the last window closes.
    QApplication::setQuitOnLastWindowClosed(false);
#ifdef Q_OS_WIN // the icon says when to come to the front, and when to close
    QWinEventNotifier shown(CreateEventW(nullptr, FALSE, FALSE, ELO_SHOW_EVENT)), ended(CreateEventW(nullptr, FALSE, FALSE, ELO_QUIT_EVENT));
    QObject::connect(&shown, &QWinEventNotifier::activated, &w, [&] { w.setWindowState(w.windowState() & ~Qt::WindowMinimized), w.show(), w.raise(), w.activateWindow(); });
    QObject::connect(&ended, &QWinEventNotifier::activated, &w, [] { QApplication::quit(); });
#else
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sig)) return 1;
    auto h = [](int n) { char c = char(n); if (write(sig[0], &c, 1) < 0) {} };
    signal(SIGUSR1, h), signal(SIGTERM, h);
    QSocketNotifier woken(sig[1], QSocketNotifier::Read);
    QObject::connect(&woken, &QSocketNotifier::activated, &w, [&] {
        char c = 0;
        if (read(sig[1], &c, 1) == 1 && c == SIGTERM) QApplication::quit();
        else to_front(&w);
    });
#endif
    // The tray can start a transfer or remote access without showing a window.
    if (files || (argc > 1 && !strcmp(argv[1], "--serve"))) w.chats->only_serve();
    else w.show();
    if (w.isVisible() && qEnvironmentVariableIsEmpty("ELO_SHOT")) w.u->check();
    // tests: accept the new version without a click (the system still asks for the password)
    if (qEnvironmentVariableIsSet("ELO_UPDATE_GO")) QObject::connect(w.u, &Updater::changed, &w, [&w, once = false]() mutable {
        if (!once && w.u->state == Updater::Found) once = true, w.update->go->click();
    }, Qt::QueuedConnection);
    // tests: pictures of the window, the add dialog and the settings
    QByteArray shot = qgetenv("ELO_SHOT");
    if (!shot.isEmpty()) QTimer::singleShot(qEnvironmentVariableIntValue("ELO_SHOT_MS"), &w, [&] {
        QString d = shot;
        w.grab().save(d + "-window.png");
        if (w.s->alive) {
            for (const auto &x : w.s->now["nets"].toArray()) {
                QJsonObject n = x.toObject();
                QDialog *a = n["mine"].toBool() ? static_cast<QDialog *>(new InviteDialog(w.s, &w, n["id"].toString())) : new JoinDialog(w.s, &w, n["state"] == "joining" ? n["id"].toString() : QString());
                QString f = d + "-dialog-" + n["state"].toString() + (n["mine"].toBool() ? "-mine" : "");
                a->show(), QApplication::processEvents(), a->grab().save(f + ".png");
                if (auto *i = dynamic_cast<InviteDialog *>(a); i && i->step == InviteDialog::Code) {
                    i->code->setText(w.s->now["code"].toString()), i->make->click();
                    QElapsedTimer t;
                    for (t.start(); i->step == InviteDialog::Code && t.elapsed() < 2000;) QApplication::processEvents(QEventLoop::AllEvents, 20);
                    i->grab().save(f + "-sent.png");
                }
                a->close();
            }
            if (QString id = w.s->now["peers"].toArray().at(0).toObject()["id"].toString(); !id.isEmpty()) {
                auto *f = new FriendDialog(w.s, &w, id, new TrustPage(w.chats, id));
                f->show();
                for (int i = 0; i < f->tabs->count(); i++) f->tabs->setCurrentIndex(i), QApplication::processEvents(), f->grab().save(d + QStringList{"-friend", "-trust", "-details"}[i] + ".png");
                f->close();
                auto *q = new PingDialog(w.s, &w, id);
                q->beat.stop(), q->least = 13.2, q->most = 41, q->sum = 15.1 * 30, q->got = 30, q->gone = 1;
                for (int i = 0; i < 30; i++) q->bars->v << (i == 17 ? -1 : i == 9 ? 41 : 13.2 + i * 7 % 5);
                q->add(14.3), q->show(), q->grab().save(d + "-ping.png"), q->close();
            }
            for (auto i = w.chats->all.begin(); i != w.chats->all.end(); ++i) { // half way
                for (const ItemP &x : i.value()) if (x->state == "going" || (x->state == "done" && !x->mine)) x->job = std::make_shared<Job>(), x->job->done = x->size * 2 / 5, x->job->end = Job::Fine, x->speed = 11.4e6;
                for (const ItemP &x : i.value()) if (x->state == "going") x->job->end = Job::Running;
                w.chats->show(i.key());
                auto *k = w.chats->windows[i.key()];
                QApplication::processEvents(), k->fill(), k->grab().save(d + "-chat-" + i.key() + ".png");
                Faces q(k);
                q.show(), q.grab().save(d + "-faces.png"), k->close();
            }
            auto *photo = new PhotoDialog(w.s, &w);
            photo->show(), photo->grab().save(d + "-photo.png"), photo->close();
            auto *b = new Settings(w.s, w.u, &w);
            b->show();
            for (int i = 0; i < b->tabs->count(); i++) b->tabs->setCurrentIndex(i), QApplication::processEvents(), b->grab().save(d + QStringList{"-settings", "-alerts", "-network", "-p2p", "-plugins", "-about"}[i] + ".png");
            b->close();
            w.u->state = Updater::Found, w.u->version = QString("0.%1.0").arg(QVersionNumber::fromString(ELO_VERSION).minorVersion() + 1), w.u->notes = "Connects faster after the PC wakes up.\nThe list of ports can be sorted, and a port that is already in it says so.\nCorrections in the Portuguese texts.";
            w.s->now["closes"] = 840, emit w.s->changed(), QApplication::processEvents(), w.grab().save(d + "-update.png");
            w.s->now["closes"] = 0, w.s->now["on"] = false, w.u->state = Updater::Working, w.u->step = T("Downloading…", "Baixando…"), emit w.s->changed(), QApplication::processEvents(), w.grab().save(d + "-update-working.png");
            w.u->state = Updater::Failed, w.u->trouble = T("The download did not finish. Try again in a moment.", "O download não terminou. Tente de novo daqui a pouco."), w.resize(w.minimumSize()), emit w.s->changed(), QApplication::processEvents(), w.grab().save(d + "-update-small.png");
            w.u->state = Updater::Done, w.resize(360, 580), emit w.s->changed(), QApplication::processEvents(), w.grab().save(d + "-update-done.png");
        }
        QApplication::quit();
    });
    return app.exec();
}
#endif
#include "window.moc"
