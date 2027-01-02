/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

// The PC of a friend used from here, and this one used by a friend. The picture
// and what the hands do go through the same connection: screen_ui.h, control.h.
// Included by chat_ui.h.
#include <array>

namespace remote {
static QSettings &file() { static QSettings f("elo", "elo"); return f; }
static constexpr int Heights[] = {720, 1080, 4320}, Speeds[] = {30, 60, 120};
static int usual() { return file().value("remote/can", int(control::Mouse | control::Keys)).toInt() & control::All; } // what the person marked the last time
static bool first() { return file().value("remote/first", true).toBool(); } // whoever sits at this PC comes before the friend
static QString name_of(const QJsonObject &f, bool admin) // of what asks for the PC of a friend
{
    const bool lets = f["lets"].toBool();
    return admin ? T("Ask for access as administrator", "Pedir acesso como administrador") : lets ? T("Use this PC", "Usar este PC") : T("Ask for remote access", "Pedir acesso remoto");
}
// Only Windows keeps programs of the administrator away from the other ones, and
// only it has something to allow here. The service believes a yes to that from
// a program that runs as administrator itself, so this starts one, and Windows
// asks the person. The programs that test the window say something else here.
#ifdef Q_OS_WIN
static void windows_asks(QWidget *over, const QString &what, std::function<void(bool)> done)
{
    auto ok = std::make_shared<bool>(false);
    QThread *t = QThread::create([ok, what, h = reinterpret_cast<HWND>(over->window()->winId())] {
        const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/elod.exe").toStdWString(), say = ("admin on " + what).toStdWString();
        SHELLEXECUTEINFOW x{};
        DWORD r = 1;
        x.cbSize = sizeof x, x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI, x.hwnd = h, x.lpVerb = L"runas", x.lpFile = exe.c_str(), x.lpParameters = say.c_str(), x.nShow = SW_HIDE;
        (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (ShellExecuteExW(&x) && x.hProcess) WaitForSingleObject(x.hProcess, 20000), GetExitCodeProcess(x.hProcess, &r), CloseHandle(x.hProcess);
        CoUninitialize(), *ok = !r;
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    QObject::connect(t, &QThread::finished, over, [ok, done] { done(*ok); });
    t->start();
}
inline bool has_admin = true;
inline std::function<void(QWidget *over, const QString &what, std::function<void(bool)> done)> as_admin = windows_asks;
#else
inline bool has_admin = false;
inline std::function<void(QWidget *over, const QString &what, std::function<void(bool)> done)> as_admin;
#endif
}

// One of the three things that a friend may use: a large button that stays in.
class Can : public QAbstractButton {
public:
    const int bit;
    explicit Can(int b) : bit(b)
    {
        setCheckable(true), setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed), setCursor(Qt::PointingHandCursor);
        setText(b == control::Mouse ? QString("Mouse") : b == control::Keys ? T("Keyboard", "Teclado") : T("Controller", "Controle")), setAccessibleName(text());
    }
    QSize sizeHint() const override { return {100, 92}; }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        const bool on = isChecked() && isEnabled();
        const QColor ink = !isEnabled() ? look::faint : on || underMouse() ? look::text : look::soft;
        const double c = width() / 2.;
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(QPen(on ? look::soft : hasFocus() ? look::faint : look::raised, 1.3)), g.setBrush(on ? look::raised : underMouse() && isEnabled() ? look::over : look::back);
        g.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 11, 11);
        g.save(), g.translate(c, 29), g.scale(1.5, 1.5), g.setBrush(Qt::NoBrush), g.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        bit == control::Mouse ? Glyph::mouse(g) : bit == control::Keys ? Glyph::keyboard(g) : Glyph::pad(g);
        g.restore();
        g.setFont(sized(font(), .95, true)), g.setPen(ink), g.drawText(QRectF(0, 49, width(), 20), Qt::AlignCenter, text());
        QFont f = sized(font(), .78);
        g.setFont(f), g.setPen(isEnabled() ? look::soft : look::faint);
        g.drawText(QRectF(0, 67, width(), 16), Qt::AlignCenter, bit == control::Mouse ? T("move and click", "mover e clicar") : bit == control::Keys ? T("all the keys", "todas as teclas") : QString("Xbox, PlayStation"));
        if (!on) return;
        g.setPen(Qt::NoPen), g.setBrush(look::online), g.drawEllipse(QPointF(width() - 15, 15), 7, 7);
        g.setBrush(Qt::NoBrush), g.setPen(QPen(look::back, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)), g.drawPolyline(QPolygonF{QPointF(width() - 18, 15.2), QPointF(width() - 15.8, 17.4), QPointF(width() - 11.9, 12.8)});
    }
};
class Abilities : public QWidget {
public:
    Can *each[3] = {new Can(control::Mouse), new Can(control::Keys), new Can(control::Pad)};
    std::function<void()> news; // the person changed it
    Abilities()
    {
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(0, 0, 0, 0), h->setSpacing(8);
        for (Can *c : each) h->addWidget(c, 1), connect(c, &QAbstractButton::clicked, this, [this] { if (news) news(); });
    }
    int bits() const { int b = 0; for (Can *c : each) b |= c->isChecked() ? c->bit : 0; return b; }
    void set(int b) { for (Can *c : each) c->setChecked(b & c->bit); }
};
// The controllers of a friend need something of this PC that may not be there.
class PadHelp : public QWidget {
public:
    QLabel *why = label("", look::soft, .93);
#ifdef Q_OS_WIN
    // The driver ViGEmBus, from the page of its author: the last version, that of 2023, still signed by Microsoft
    static constexpr const char *Driver = "https://github.com/nefarius/ViGEmBus/releases/download/v1.22.0/ViGEmBus_1.22.0_x64_x86_arm64.exe",
                                *Sum = "89220a7865076b342892f98865f3499fb7c4cfd673159e89d352c360fd014c6a";
    QPushButton *get = button(T("Install", "Instalar"), false, true);
#else
    QPushButton *get = button(T("Allow", "Permitir"), false, true);
#endif
    std::function<void()> changed; // it came or went, and the dialog may need another size
    PadHelp()
    {
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(0, 2, 0, 0), h->setSpacing(10), h->addWidget(why, 1), h->addWidget(get, 0, Qt::AlignVCenter);
#ifdef Q_OS_WIN
        why->setText(T("A controller here needs ViGEmBus, a free driver, only once. Elo brings it from the page of its author (6 MB).", "Um controle aqui precisa do ViGEmBus, um driver gratuito, só uma vez. O Elo baixa da página do autor (6 MB)."));
#else
        why->setText(T("A controller here needs your permission, only once.", "Um controle aqui precisa da sua permissão, só uma vez."));
#endif
        connect(get, &QPushButton::clicked, this, &PadHelp::ask);
    }
    bool fill(bool wanted) // true: it came or went
    {
        const bool show = wanted && !control::PadsOut::possible(), was = !isHidden();
        setVisible(show);
        return show != was;
    }
    void done(const QString &bad)
    {
        get->setEnabled(true);
        if (!bad.isEmpty()) why->setText(bad);
        fill(true);
        if (changed) changed();
    }
#ifdef Q_OS_WIN
    void ask()
    {
        auto bad = std::make_shared<QString>();
        QThread *t = QThread::create([bad, me = QPointer<PadHelp>(this), over = reinterpret_cast<HWND>(window()->winId())] {
            const QTemporaryDir d;
            const std::wstring f = QDir::toNativeSeparators(d.filePath("ViGEmBus_1.22.0.exe")).toStdWString();
            if (DWORD e = elo_download(QString(Driver).toStdWString().c_str(), f.c_str(), false, 180, 20000000)) {
                *bad = elo_barred(e) ? T("The antivirus stopped the download.", "O antivírus barrou o download.") : T("The download did not finish. Try again in a moment.", "O download não terminou. Tente de novo daqui a pouco.");
                return;
            }
            // held from the check to the end: nobody can put another file in its place
            HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            QCryptographicHash sum(QCryptographicHash::Sha256);
            std::vector<char> b(65536);
            for (DWORD n = 0; h != INVALID_HANDLE_VALUE && ReadFile(h, b.data(), DWORD(b.size()), &n, nullptr) && n;) sum.addData(QByteArray(b.data(), int(n)));
            if (sum.result().toHex() != Sum) *bad = T("The download is not the driver that Elo knows, and was not opened.", "O download não é o driver que o Elo conhece, e não foi aberto.");
            else {
                QMetaObject::invokeMethod(qApp, [me] { if (me) me->why->setText(T("Installing. Windows asks for your permission…", "Instalando. O Windows pede a sua permissão…")); }, Qt::QueuedConnection);
                SHELLEXECUTEINFOW x{};
                DWORD r = 1;
                x.cbSize = sizeof x, x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI, x.hwnd = over, x.lpVerb = L"runas", x.lpFile = f.c_str(), x.lpParameters = L"/passive /norestart", x.nShow = SW_SHOWNORMAL;
                (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                if (!ShellExecuteExW(&x) || !x.hProcess) *bad = T("Without the permission nothing was changed.", "Sem a permissão, nada foi mudado.");
                else {
                    WaitForSingleObject(x.hProcess, INFINITE), GetExitCodeProcess(x.hProcess, &r), CloseHandle(x.hProcess);
                    for (int i = 0; i < 50 && !control::PadsOut::possible(); i++) Sleep(100); // the driver starts a moment later
                    if (!control::PadsOut::possible()) *bad = !r || r == ERROR_SUCCESS_REBOOT_REQUIRED ? T("Done. It works after you restart this PC.", "Pronto. Funciona depois que você reiniciar este PC.") : T("The driver was not installed (%1).", "O driver não foi instalado (%1).").arg(r);
                }
                CoUninitialize();
            }
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        });
        get->setEnabled(false), why->setText(T("Downloading…", "Baixando…"));
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        connect(t, &QThread::finished, this, [this, bad] { done(*bad); });
        t->start();
    }
#else
    void ask()
    {
        auto *p = new QProcess(this);
        get->setEnabled(false), p->setProcessChannelMode(QProcess::MergedChannels);
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) p->deleteLater(), done(T("This PC has no pkexec to ask for it.", "Este PC não tem o pkexec para pedir isso.")); });
        connect(p, &QProcess::finished, this, [this, p](int code) {
            p->deleteLater();
            done(!code && !control::PadsOut::possible() ? T("Done. It works after you sign in again.", "Pronto. Funciona depois que você entrar de novo na sessão.")
                 : !code || code == 126 || code == 127 ? QString() : T("It did not work: ", "Não deu certo: ") + QString::fromLocal8Bit(p->readAll()).trimmed().right(200)); // 126 and 127: nobody said yes
        });
        p->start("pkexec", {QCoreApplication::applicationDirPath() + "/elo-pads", "on"});
    }
#endif
};

// After "Accept", and again with "Change": what the friend may use now.
class ControlDialog : public QDialog {
public:
    std::function<void(int can, bool sound, bool first)> go;
    std::function<void(bool on, std::function<void(bool)> done)> as_admin; // Windows asks the person for the first
    Abilities *may = new Abilities;
    PadHelp *help = new PadHelp;
    Switch *sound = new Switch, *first = new Switch, *admin = new Switch;
    QLabel *refused = label(T("Windows did not get your yes, so it stays off.", "O Windows não recebeu o seu sim, então fica desligado."), look::trouble, .93);
    QPushButton *yes, *no;
    // with_admin: the friend asked for that too; with live it is so already
    ControlDialog(QWidget *p, const QString &who, int can, bool with_sound, bool comes_first, bool live, bool with_admin = false) : QDialog(p), yes(button(live ? T("Done", "Pronto") : T("Let in", "Liberar"), true)), no(live ? nullptr : button(T("Cancel", "Cancelar")))
    {
        setWindowTitle(T("Remote access", "Acesso remoto"));
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 18, 18, 18), v->setSpacing(12);
        const bool sees = control::Owner::possible();
        v->addWidget(label((live ? T("It changes at once, without stopping.", "Muda na hora, sem parar.")
                                : (QGuiApplication::screens().size() > 1 ? T("%1 will see your screens, and what you mark here works as if sitting at this PC. You can change it or stop at any moment.", "%1 vai ver as suas telas, e o que você marcar aqui funciona como se estivesse sentado neste PC. Você pode mudar ou parar a qualquer momento.")
                                                                         : T("%1 will see your screen, and what you mark here works as if sitting at this PC. You can change it or stop at any moment.", "%1 vai ver a sua tela, e o que você marcar aqui funciona como se estivesse sentado neste PC. Você pode mudar ou parar a qualquer momento.")).arg(who))
                               + (sees ? T(" Ctrl+F3 throws %1 out at once.", " Ctrl+F3 tira %1 na hora.").arg(who) : QString()), look::soft, .95));
        auto *c = new Card;
        c->in->addWidget(label(T("What may %1 use?", "O que %1 pode usar?").arg(who), look::text, 1.08, true)), c->in->addSpacing(2), c->in->addWidget(may), c->in->addWidget(help);
        auto row = [c](Switch *b, const QString &title, const QString &text) {
            auto *h = new QHBoxLayout;
            auto *l = new QVBoxLayout;
            l->setSpacing(2), l->addWidget(label(title, look::text, 1, true)), l->addWidget(label(text, look::soft, .93));
            h->setSpacing(14), h->addLayout(l, 1), h->addWidget(b, 0, Qt::AlignVCenter), c->in->addSpacing(6), c->in->addLayout(h), b->setAccessibleName(title);
        };
        if (sees) row(first, T("You come first", "Você tem prioridade"), T("When you use this PC, %1 waits 3 seconds.", "Quando você mexe, %1 espera 3 segundos.").arg(who));
        else first->setParent(this), first->hide();
        if (remote::has_admin) row(admin, T("Also as administrator", "Também como administrador"), (with_admin && !live ? T("%1 asks for it. ", "%1 pediu isso. ").arg(who) : QString())
            + T("Answers when Windows asks for permission, and uses programs of the administrator. Only for somebody you trust. Windows asks you first, about elod.exe.", "Responde quando o Windows pede permissão e usa programas de administrador. Só para quem você confia. Antes o Windows pergunta a você, sobre o elod.exe."));
        else admin->setParent(this), admin->hide();
        c->in->addWidget(refused), refused->hide();
        row(sound, T("Sound of this PC", "Som deste PC"), T("Without Elo and the talk apps.", "Sem o Elo e os apps de conversa.")), v->addWidget(c);
        if (!live) {
            auto *a = label(Capture::asks(), look::soft, .95);
            v->addWidget(a), a->setVisible(!a->text().isEmpty());
            if (Capture::chosen()) { // GNOME does not ask again by itself, not even when there is another screen now
                auto *w = new QWidget;
                auto *k = new QHBoxLayout(w);
                auto *x = button(T("Choose again", "Escolher de novo"), false, true);
                k->setContentsMargins(0, 0, 0, 0), k->setSpacing(10), k->addWidget(label(T("Your friend sees the screens that you marked the last time.", "O seu amigo vê as telas que você marcou da última vez."), look::soft, .95), 1), k->addWidget(x, 0, Qt::AlignVCenter), v->addWidget(w);
                connect(x, &QPushButton::clicked, this, [this, a, w] { Capture::chosen(true), a->setText(Capture::asks()), a->show(), w->hide(), fit_to(this); });
            }
        }
        may->set(can), sound->set(with_sound), first->set(comes_first), admin->set(with_admin && remote::has_admin);
        auto *b = new QHBoxLayout;
        b->setSpacing(8);
        if (no) b->addWidget(no, 1), connect(no, &QPushButton::clicked, this, &QDialog::reject);
        b->addWidget(yes, 1), v->addLayout(b);
        auto changed = [this, live] { if (help->fill(may->bits() & control::Pad)) fit_to(this); if (live) tell(); };
        may->news = changed, help->changed = [this, live] { fit_to(this); if (live) tell(); };
        for (Switch *x : {sound, first}) connect(x, &QAbstractButton::clicked, this, [x, changed] { x->set(!x->isChecked()), changed(); });
        connect(admin, &QAbstractButton::clicked, this, [this, live] {
            const bool on = !admin->isChecked();
            admin->set(on), refused->hide(), fit_to(this);
            if (live && on) ask([] {});
            else if (live && as_admin) as_admin(false, {});
        });
        connect(yes, &QPushButton::clicked, this, [this, live] {
            if (live) return accept();
            auto in = [this] { accept(), tell(); };
            admin->isChecked() ? ask(in) : in(); // that yes first: the friend comes in with all of it
        });
        help->fill(can & control::Pad), resize(400, 10), yes->setFocus();
    }
    void ask(std::function<void()> then)
    {
        const QString was = yes->text();
        for (QWidget *w : {static_cast<QWidget *>(yes), static_cast<QWidget *>(admin)}) w->setEnabled(false);
        yes->setText(T("Answer Windows…", "Responda ao Windows…"));
        as_admin(true, [this, was, then](bool ok) {
            for (QWidget *w : {static_cast<QWidget *>(yes), static_cast<QWidget *>(admin)}) w->setEnabled(true);
            yes->setText(was), activateWindow();
            if (ok) return then();
            admin->set(false), refused->show(), fit_to(this);
        });
    }
    void tell()
    {
        remote::file().setValue("remote/can", may->bits()), remote::file().setValue("remote/sound", sound->isChecked()), remote::file().setValue("remote/first", first->isChecked());
        if (go) go(may->bits(), sound->isChecked(), first->isChecked());
    }
    void showEvent(QShowEvent *e) override { fit_to(this), QDialog::showEvent(e); }
};

// Over everything while somebody uses this PC: who it is, and the way to end it.
// The friend sees it in the picture too, or would press in it without knowing.
// Both can fold it, and then a red dot stays at the edge that brings it back. The
// button ends it at once for the person here, and asks the friend first. Wayland
// lets no program be there: the icon near the clock and the desktop itself say it.
class Presence : public QWidget {
public:
    // to fold it, and with small the dot that is left
    class Fold : public QAbstractButton {
    public:
        const bool small;
        Fold(QWidget *p, bool s) : QAbstractButton(p), small(s)
        {
            setFixedSize(s ? QSize(46, 18) : QSize(26, 26)), setCursor(Qt::PointingHandCursor), setFocusPolicy(Qt::NoFocus);
            setToolTip(s ? T("Show who is using this PC", "Mostrar quem está usando este PC") : T("Hide. The red dot brings it back.", "Esconder. O ponto vermelho traz de volta.")), setAccessibleName(s ? T("Show", "Mostrar") : T("Hide", "Esconder"));
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter g(this);
            const double x = small ? 31 : width() / 2., y = height() / 2., d = small ? 2 : -2;
            g.setRenderHint(QPainter::Antialiasing);
            if (small) g.setPen(Qt::NoPen), g.setBrush(QColor(0xff, 0x6b, 0x6b)), g.drawEllipse(QPointF(15, y), 4.5, 4.5);
            else if (underMouse()) g.setPen(Qt::NoPen), g.setBrush(look::raised), g.drawRoundedRect(rect(), 7, 7);
            g.setPen(QPen(underMouse() ? look::text : look::soft, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)), g.drawPolyline(QPolygonF{{x - 4.5, y - d}, {x, y + d}, {x + 4.5, y - d}});
        }
    };
    const QString who;
    QLabel *text = label("", look::text, .95, true), *keys = label("Ctrl+F3", look::soft, .9);
    QPushButton *halt = MyScreen::halt_button(), *no = button(T("No", "Não"), false, true);
    Fold *fold = new Fold(this, false), *dot = new Fold(this, true);
    QTimer clock, sure;             // sure: the friend was asked, and that ends by itself
    static bool can() { return !QGuiApplication::platformName().startsWith("wayland"); }
    Presence(const QString &w, std::function<void()> stop, bool as_admin = false) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus), who(w), admin_(as_admin)
    {
        setAttribute(Qt::WA_ShowWithoutActivating), setAttribute(Qt::WA_TranslucentBackground), setWindowTitle(T("Remote access", "Acesso remoto"));
        auto *h = new QHBoxLayout(this);
        h->setSizeConstraint(QLayout::SetFixedSize), h->setSpacing(12), h->addWidget(text), h->addWidget(keys), h->addWidget(halt), h->addWidget(no), h->addWidget(fold), h->addWidget(dot), text->setWordWrap(false);
        for (QPushButton *b : {halt, no}) b->setFocusPolicy(Qt::NoFocus);
        connect(halt, &QPushButton::clicked, this, [this, stop] {
            if (theirs() && !sure.isActive()) return sure.start(8000), fill();
            QMetaObject::invokeMethod(qApp, stop, Qt::QueuedConnection); // it takes this window away
        });
        sure.setSingleShot(true), connect(&sure, &QTimer::timeout, this, &Presence::fill), connect(no, &QPushButton::clicked, this, [this] { sure.stop(), fill(); });
        connect(fold, &QAbstractButton::clicked, this, [this] { folded(true); }), connect(dot, &QAbstractButton::clicked, this, [this] { folded(false); });
        fill();
        const QRect r = area();
        // beside the middle, where the friend has the options of the remote access, and not over the buttons of a window
        move(qMax(r.x(), qMin(r.center().x() + 160, r.right() - width() - 150)), r.y() + 8), show();
        connect(&clock, &QTimer::timeout, this, &QWidget::raise), clock.start(2000); // others want to be over everything too
    }
    void admin(bool on) { if (std::exchange(admin_, on) != on) fill(); }
    void folded(bool on)
    {
        if (on == small) return;
        const int middle = x() + width() / 2;
        if (on) was = pos();
        small = on, sure.stop(), fill();
        if (on) move(middle - width() / 2, area().y());
        else move(was);
    }
    // whose click that was. Windows brings with it what SendInput gave it, also when this PC is slow
#ifdef Q_OS_WIN
    bool from_there = false;
    bool theirs() { return std::exchange(from_there, false); }
    bool nativeEvent(const QByteArray &, void *m, qintptr *) override
    {
        if (const UINT k = static_cast<MSG *>(m)->message; k == WM_LBUTTONDOWN || k == WM_LBUTTONUP) from_there = GetMessageExtraInfo() == LPARAM(control::Theirs);
        return false;
    }
#else
    static bool theirs() { return control::Puppet::their_click(); }
#endif
    void mousePressEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton && !small && windowHandle()) windowHandle()->startSystemMove(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        const double y = small ? -14 : .5; // folded it hangs from the edge
        g.setRenderHint(QPainter::Antialiasing), g.setPen(QPen(look::faint, 1)), g.setBrush(look::card), g.drawRoundedRect(QRectF(.5, y, width() - 1, height() - y - .5), small ? 9 : 12, small ? 9 : 12);
        if (!small) g.setPen(Qt::NoPen), g.setBrush(QColor(0xff, 0x6b, 0x6b)), g.drawEllipse(QPointF(17, height() / 2.), 4.5, 4.5);
    }
private:
    bool small = false, admin_ = false;
    QPoint was;
    QRect area() const { return (screen() ? screen() : QGuiApplication::primaryScreen())->availableGeometry(); }
    void fill()
    {
        const bool ask = sure.isActive();
        text->setText(ask ? T("End the access?", "Encerrar o acesso?") : (admin_ ? T("%1 is using this PC as administrator", "%1 está usando este PC como administrador") : T("%1 is using this PC", "%1 está usando este PC")).arg(text->fontMetrics().elidedText(who, Qt::ElideRight, 170)));
        text->setVisible(!small), keys->setVisible(!small && !ask), halt->setVisible(!small), no->setVisible(!small && ask), fold->setVisible(!small && !ask), dot->setVisible(small);
        small ? layout()->setContentsMargins(0, 0, 0, 0) : layout()->setContentsMargins(30, 6, 7, 6);
        layout()->activate(), adjustSize(), update();
    }
};

// The PC of a friend. All that the mouse, the keyboard and the controllers do
// over it happens there, also what this desktop keeps for itself, such as Alt
// and Tab. Only three keys held together with a fourth one stay here.
class RemoteView : public ScreenView {
public:
    class Tab;
    // one screen of that PC: its number, in its shape. A click changes to it
    class Which : public QAbstractButton {
    public:
        QSizeF shape;
        Which(int n, QSize of, QWidget *p) : QAbstractButton(p)
        {
            const double k = of.isEmpty() ? 16 / 9. : double(of.width()) / of.height();
            shape = k < 1 ? QSizeF(15, qMin(21., 15 / k)) : QSizeF(qBound(22., 17 * k, 38.), 17);
            setText(QString::number(n)), setAccessibleName(T("Screen %1", "Tela %1").arg(n)), setToolTip(accessibleName() + QString("  ·  Ctrl+Alt+Shift+%1").arg(n)), setFixedSize(int(shape.width()) + 7, p->height());
            setCheckable(true), setAutoExclusive(true), setFocusPolicy(Qt::NoFocus), setCursor(Qt::PointingHandCursor);
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter g(this);
            QRectF r(QPointF(), shape);
            QFont f = font();
            const bool on = isChecked(), hot = underMouse();
            r.moveCenter(QRectF(rect()).center()), f.setPixelSize(11), f.setBold(true);
            g.setRenderHint(QPainter::Antialiasing), g.setOpacity(static_cast<Tab *>(parentWidget())->hot() ? 1 : .85);
            g.setPen(QPen(on || hot ? look::text : look::soft, 1.2)), g.setBrush(on ? look::text : hot ? look::raised : Qt::transparent), g.drawRoundedRect(r, 2.5, 2.5);
            g.setPen(on ? look::back : look::text), g.setFont(f), g.drawText(r, Qt::AlignCenter, text());
        }
    };
    // In the middle of the upper edge, small: it opens the bar and closes it. The
    // numbers of the screens, when that PC has more than one, are always in sight.
    class Tab : public QAbstractButton {
    public:
        double at = .5;
        int from = 0;
        bool moved = false, up = false;
        QList<QSize> had;
        QList<Which *> each;
        explicit Tab(RemoteView *p) : QAbstractButton(p) { setCursor(Qt::PointingHandCursor), setFocusPolicy(Qt::NoFocus), setFixedSize(58, 15), setAttribute(Qt::WA_NoMousePropagation), setToolTip(T("Options of the remote access", "Opções do acesso remoto")), setAccessibleName(toolTip()); }
        RemoteView *view() const { return static_cast<RemoteView *>(parentWidget()); }
        bool hot() const { return underMouse() || up; }
        void screens(const QList<QSize> &l, int now)
        {
            if (l != had) {
                const bool some = l.size() > 1 && l.size() < 10; // more than that are only in the options
                int x = 6;
                had = l, qDeleteAll(each), each.clear(), setFixedHeight(some ? 27 : 15);
                for (int i = 0; some && i < l.size(); i++) {
                    auto *w = new Which(i + 1, l[i], this);
                    each << w, w->installEventFilter(this), w->move(x, 0), w->show(), x += w->width();
                    connect(w, &QAbstractButton::clicked, this, [this, i] { view()->turn_to(i); });
                }
                setFixedWidth(some ? x + 30 : 58);
            }
            if (now >= 0 && now < each.size()) each[now]->setChecked(true);
        }
        // it goes aside when it covers something, pushed at any point of it
        bool push(QObject *b, QEvent *e) // only a button gets these: one that is on its way out is none any more
        {
            const bool down = e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick;
            if (!down && e->type() != QEvent::MouseMove && e->type() != QEvent::MouseButtonRelease) return false;
            auto *m = static_cast<QMouseEvent *>(e);
            const int now = int(m->globalPosition().x());
            if (down) return from = now - x(), moved = false;
            if (e->type() == QEvent::MouseMove && m->buttons() & Qt::LeftButton && (moved || std::abs(now - from - x()) > 4)) moved = true, at = qBound(0., double(now - from) / qMax(1, parentWidget()->width() - width()), 1.), view()->place();
            return moved && (static_cast<QAbstractButton *>(b)->setDown(false), true); // and that is no click
        }
        bool event(QEvent *e) override { return push(this, e) || QAbstractButton::event(e); }
        bool eventFilter(QObject *o, QEvent *e) override { return push(o, e); }
        void paintEvent(QPaintEvent *) override
        {
            QPainter g(this);
            const double x = each.isEmpty() ? width() / 2. : width() - 17, y = height() / 2. - .5, d = up ? -2 : 2;
            g.setRenderHint(QPainter::Antialiasing), g.setOpacity(hot() ? 1 : each.isEmpty() ? .55 : .75), g.setPen(QPen(QColor(255, 255, 255, 60), 1)), g.setBrush(QColor(24, 25, 28)), g.drawRoundedRect(QRectF(.5, -12, width() - 1, height() + 11), 8, 8);
            g.setPen(QPen(hot() ? look::text : look::soft, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)), g.drawPolyline(QPolygonF{{x - 4.5, y - d}, {x, y + d}, {x + 4.5, y - d}});
        }
    };
    Tab *tab = new Tab(this);
    Glyph *tune = new Glyph(Glyph::Tune, T("Options", "Opções"));
    Toast *tip = new Toast(this);
    QJsonObject facts;             // what that PC says of itself
    RemoteView(Service *sv, const QString &k, const QString &from, std::shared_ptr<ScreenJob> job) : ScreenView(sv, k, from, std::move(job), false)
    {
        setFocusPolicy(Qt::StrongFocus), setAttribute(Qt::WA_InputMethodEnabled, false), setAccessibleName(T("PC of ", "PC de ") + who);
        auto *h = static_cast<QHBoxLayout *>(bar->layout());
        tune->setFocusPolicy(Qt::NoFocus), h->insertWidget(h->indexOf(one), tune), bar->setAttribute(Qt::WA_NoMousePropagation);
        leave->setToolTip(T("Leave this PC", "Sair deste PC")), leave->setAccessibleName(leave->toolTip());
        connect(tune, &QAbstractButton::clicked, this, &RemoteView::options);
        connect(tab, &QAbstractButton::clicked, this, [this] { if (bar->isHidden()) open_bar(); else bar->hide(), rest(); });
        j->facts_came = [this] { learn(); }, j->pointer_came = [this] { pointer(); };
        j->shakes = [b = box](int n, int strong, int weak) { std::lock_guard<std::mutex> g(b->lock); if (b->pads) b->pads->shake(n, uint8_t(strong), uint8_t(weak)); };
        connect(&held, &QTimer::timeout, this, &RemoteView::look_at_keys);
        // GNOME gives the keyboard to a menu, and Qt says nothing to this one when it is back
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow *w) { if (w && w == window()->windowHandle() && hasFocus() && !QApplication::activePopupWidget()) grab(true); });
        dress(), place();
    }
    ~RemoteView() override
    {
        grab(false), grip.reset();
        std::unique_ptr<control::PadsIn> last; // it ends out of the lock: its thread may be waiting for it
        { std::lock_guard<std::mutex> g(box->lock); last.swap(box->pads); }
    }
    bool types() const override { return !ended; }
    QSize shape() const override { return {0, 0}; } // all the room there is, with the picture in the middle: another screen moves nothing here
    QString farewell() const override { return T("The remote access ended", "O acesso remoto terminou"); }

    // ----------------------------------------------------------- what is used
    int can() const { return may; }
    bool playing() const { return game_; }
    const Capture::Pointer &there() const { return p; } // the pointer of that PC
    // the mouse and the keyboard work there, or here again
    void grab(bool on)
    {
        if (on == holds || (on && ended)) return;
        holds = on;
        if (!on) return let_go(), game(false), grip ? grip->keys(false) : void(), still(true), dress();
        if (QWindow *w = window()->windowHandle(); w && (!grip || w != of)) {
            of = w, grip.reset(control::Grip::make(w));
            grip->moved = [this](double x, double y) { by(x, y); };
            grip->pressed = [this](int code, char letter, bool now, bool again) { type(code, letter, now, again); };
        }
        allow(), still(false), dress();
    }
    // the keys, also from a thread of the system
    void type(int code, char letter, bool on, bool again)
    {
        if (code < 1 || code >= control::KeysMost) return;
        {
            std::lock_guard<std::mutex> g(typing);
            if (!holds || (!on && !down[code])) return;
            if (const int n = many; on && n > 1 && (code == 105 || code == 106 || (code > 1 && code < 2 + qMin(n, 9))) && three()) { // the arrows and the numbers: another screen. The three stay down, for the next one
                if (!again) QMetaObject::invokeMethod(this, [this, code] { turn_to(code < 11 ? code - 2 : shows + (code == 106 ? 1 : -1)), say(T("Screen %1", "Tela %1").arg(shows + 1), 1500); }, Qt::QueuedConnection);
                return;
            }
            if (on && !again && three()) {
                if (!letter) letter = code == 44 ? 'Z' : code == 33 ? 'F' : code == 50 ? 'M' : code == 16 ? 'Q' : 0; // what is written there is not of our letters: by the place
                if (letter && strchr("ZFMQ", letter)) return void(QMetaObject::invokeMethod(this, [this, letter] { command(letter); }, Qt::QueuedConnection));
            }
            down[code] = on;
        }
        if (on && !again && waits) QMetaObject::invokeMethod(this, [this] { tried(); }, Qt::QueuedConnection);
        if (may & control::Keys) j->wire->key(code, again && on ? 2 : on);
    }
    void command(char what)
    {
        let_go();
        if (what == 'Z') clearFocus(), say(T("Your mouse and keyboard are here again. Click the picture to go back.", "Seu mouse e teclado voltaram para cá. Clique na imagem para entrar de novo."));
        else if (what == 'F') flip();
        else if (what == 'M') by_hand = true, game(!game_);
        else if (what == 'Q') { if (alone) flip(); close(); }
    }
    void turn_to(int n) // another screen of that PC, and after the last one the first
    {
        if (many < 2 || ended) return;
        shows = (n + many) % many, wish.start(), tab->screens(tab->had, shows), j->wire->say('s', shows);
        QTimer::singleShot(3100, Qt::PreciseTimer, this, [this] { if (!ended && wish.isValid()) learn(); }); // another kind may come before the 3000 of learn()
    }
    // For a game: it wants to know how far the mouse went, not where it is.
    void game(bool on, bool itself = false)
    {
        if (on == game_ || (on && (!holds || !(may & control::Mouse)))) return;
        { std::lock_guard<std::mutex> g(typing); rest_ = {}; }
        game_ = on, by_itself = itself, hidden.invalidate();
        if (on && !rect().contains(mapFromGlobal(QCursor::pos()))) QCursor::setPos(mapToGlobal(rect().center())); // it is held where it is, and clicks there
        locked = on && grip && grip->lock(true);
        if (!on && grip) grip->lock(false);
        if (on && !locked) last = QCursor::pos(), put.invalidate(), to_middle();
        if (on) bar->hide(); // nothing here can be clicked meanwhile
        place(), dress();
        if (on) say(T("Game mouse on. %1 turns it off.", "Mouse de jogo ligado. %1 desliga.").arg("Ctrl+Alt+Shift+M"));
    }
    void quality(int height, int fps, int share)
    {
        remote::file().setValue("remote/height", height), remote::file().setValue("remote/fps", fps), remote::file().setValue("remote/share", share);
        j->wire->say('q', height >> 8, height & 255, fps, share);
    }

    // ---------------------------------------------------------------- the news
    void learn()
    {
        QByteArray b;
        { std::lock_guard<std::mutex> g(j->lock); b = j->facts; }
        const bool first = facts.isEmpty();
        facts = QJsonDocument::fromJson(b).object();
        const int now = facts["can"].toInt() & control::All, was = may;
        QList<QSize> l;
        for (const auto &x : facts["screens"].toArray()) if (const QJsonArray a = x.toArray(); l.size() < 32) l << QSize(a[0].toInt(), a[1].toInt());
        const int seen_ = qBound(0, facts["screen"].toInt(), qMax(0, int(l.size()) - 1));
        if (seen_ == shows || l != tab->had || !wish.isValid() || wish.hasExpired(3000)) shows = seen_, wish.invalidate(); // else it answers the wish before the last one
        many = int(l.size()), tab->screens(l, shows);
        may = now, allow(), dress();
        if (!(now & control::Mouse)) game(false);
        const bool with = facts["admin"].toBool(), had = std::exchange(admin, with), knows = facts.contains("bars"); // since 0.27.0
        const int stops = std::exchange(bars, knows ? facts["bars"].toInt() : facts["barred"].toBool() ? int(Capture::Above) : int(Capture::Open));
        const QString back = T("%1 gives your mouse and keyboard back", "%1 devolve o seu mouse e teclado").arg("Ctrl+Alt+Shift+Z");
        if (first) quality(wants_height(), wants_speed(), wants_share()), say(!now ? T("You can only watch", "Você só pode assistir") : with ? T("You are administrator on that PC.", "Você está como administrador nesse PC.") + " " + back : back, 6000);
        else if (bars == Capture::Above && bars != stops && now & (control::Mouse | control::Keys)) say(T("That window belongs to the administrator: only somebody at that PC can use it", "Essa janela é de administrador: só quem está nesse PC consegue mexer nela") + (knows ? T(", or you with administrator access", ", ou você com acesso de administrador") : QString()), 6000);
        else if (with != had) say(with ? T("You are administrator on that PC now", "Agora você está como administrador nesse PC") : T("You are not administrator on that PC any more", "Você não está mais como administrador nesse PC"), 5000);
        else if (now != was) say(!now ? T("You can only watch now", "Agora você só pode assistir") : T("You can use now: ", "Agora você pode usar: ") + names_of(now));
        if (const bool q = facts["asks"].toBool(); q != asks || (bars != stops && qMax(bars, stops) >= Capture::Asks)) asks = q, tip->hide(), still_asks();
        if (const bool q = facts["wait"].toBool(); waits.exchange(q) != q) { // that person does something, or not any more
            if (std::exchange(told_wait, false)) tip->hide(), still_asks();
            hidden.invalidate(), dress(), drawn = draws(), update();
        }
        if (now & control::Pad && !facts["pads"].toBool() && (first || !(was & control::Pad))) say(T("Controllers do not work on that PC yet", "Controles ainda não funcionam nesse PC"), 5000);
        look();
    }
    void tried() // it does nothing there now
    {
        if (!waits || ended || std::exchange(told_wait, true)) return;
        say(T("%1 is using that PC now. You go on 3 seconds after they stop.", "%1 está mexendo nesse PC agora. Você continua 3 segundos depois que parar.").arg(who), 600000);
    }
    void still_asks() // the picture stands still for as long as this takes
    {
        if (ended) return;
        if (asks) say(T("The desktop of that PC asks for the permission again. Somebody there has to answer.", "O ambiente desse PC está pedindo a permissão de novo. Alguém lá precisa responder."), 600000);
        else if (bars == Capture::Asks) say(T("Windows is asking something on that PC. Only somebody there can answer", "O Windows está perguntando algo nesse PC. Só responde quem está lá") + (admin ? QString() : T(", or you with administrator access", ", ou você com acesso de administrador")) + ".", 600000);
        else if (bars == Capture::Locked) say(T("That PC is locked. Only somebody there can unlock it.", "Esse PC está bloqueado. Só quem está lá pode desbloquear."), 600000);
    }
    static QString names_of(int bits)
    {
        QStringList l;
        if (bits & control::Mouse) l << "mouse";
        if (bits & control::Keys) l << T("keyboard", "teclado");
        if (bits & control::Pad) l << T("controller", "controle");
        return l.join(", ");
    }
    void pointer()
    {
        const Capture::Pointer was = p;
        { std::lock_guard<std::mutex> g(j->lock); p = j->pointer, wide = j->pointer_wide; }
        // it went somewhere without me: somebody moves it there
        const QSizeF z = area().size();
        const QPointF off((p.x - sent.x()) * z.width(), (p.y - sent.y()) * z.height());
        const bool other = !mine() && QPointF::dotProduct(off, off) > 9;
        const bool drew = drawn;
        if (other) others = true;
        if (p.shape != was.shape || p.seen != was.seen || p.apart != was.apart) dress();
        if (p.seen && game_ && by_itself) game(false);
        if (p.seen) hidden.invalidate();
        drawn = draws();
        if (drew) update(spot(was));
        if (drawn) update(spot(p));
    }
    void look() override
    {
        ScreenView::look();
        if (int ms = person()["ms"].toInt(-1); ms >= 0 && !info->text().isEmpty()) info->setText(info->text() + "  ·  " + (ms ? QString::number(ms) + " ms" : QString("< 1 ms"))), place();
    }

    // ------------------------------------------------------------- the picture
    QRectF area() const // where that screen is, in this widget
    {
        std::lock_guard<std::mutex> g(j->lock);
        return j->image.isNull() ? QRectF(rect()) : place_of(j->image.size());
    }
    void place() override
    {
        info->setVisible(!info->text().isEmpty() && width() >= (sound ? 620 : 470)), speaker->setVisible(sound), level->setVisible(sound && width() >= 420);
        bar->layout()->invalidate();
        const QSize n = bar->sizeHint();
        tab->move(int((width() - tab->width()) * tab->at), 0), tab->setVisible(!ended && !game_);
        if (const bool up = !bar->isHidden(); up != tab->up) tab->up = up, tab->update();
        bar->setGeometry(qBound(0, tab->x() + (tab->width() - n.width()) / 2, qMax(0, width() - n.width())), tab->height() + 4, n.width(), n.height());
        tab->raise(), bar->raise();
    }
    void resizeEvent(QResizeEvent *e) override
    {
        ScreenView::resizeEvent(e), dress();
        if (!tip->isHidden()) say(tip->text(), qMax(1, tip->t.remainingTime())); // in the middle of the new width
    }
    void options()
    {
        auto *m = new QMenu(this);
        auto shape = [](QMenu *k) { k->setWindowFlag(Qt::FramelessWindowHint), k->setAttribute(Qt::WA_TranslucentBackground), k->setStyleSheet("QMenu::item { padding-left: 30px; } QMenu::indicator { width: 12px; height: 12px; left: 10px; }"); };
        m->setAttribute(Qt::WA_DeleteOnClose), shape(m);
        auto pick = [&](const QString &title, const QStringList &names, int now, std::function<void(int)> f) {
            auto *k = m->addMenu(title);
            auto *g = new QActionGroup(k);
            shape(k);
            for (int i = 0; i < names.size(); i++) {
                auto *a = k->addAction(names[i]);
                a->setCheckable(true), a->setChecked(i == now), g->addAction(a);
                connect(a, &QAction::triggered, this, [f, i] { f(i); });
            }
        };
        QStringList screens;
        for (int i = 1; i <= many; i++) screens << T("Screen %1", "Tela %1").arg(i) + (i < 10 ? QString("\tCtrl+Alt+Shift+%1").arg(i) : QString());
        if (screens.size() > 1) pick(T("Screen", "Tela"), screens, shows, [this](int i) { turn_to(i); });
        auto at = [](const int *l, int n, int v) { return int(std::find(l, l + n, v) - l); };
        pick(T("Picture", "Imagem"), {"720p", "1080p", T("Native", "Nativa")}, at(remote::Heights, 3, wants_height()), [this](int i) { quality(remote::Heights[i], wants_speed(), wants_share()); });
        pick(T("Speed", "Velocidade"), {"30 fps", "60 fps", "120 fps"}, at(remote::Speeds, 3, wants_speed()), [this](int i) { quality(wants_height(), remote::Speeds[i], wants_share()); });
        pick(T("Connection", "Conexão"), {T("Light", "Econômica"), T("Balanced", "Equilibrada"), T("Full", "Máxima")}, wants_share(), [this](int i) { quality(wants_height(), wants_speed(), i); });
        if (may & control::Keys) { // where the desktop here does not let go of them
            auto *k = m->addMenu(T("Press there", "Apertar lá"));
            shape(k);
            static const struct { const char *en, *por; std::vector<int> keys; } all[] = {{"Alt+Tab", "Alt+Tab", {56, 15}}, {"System key", "Tecla do sistema", {125}}, {"Alt+F4", "Alt+F4", {56, 62}}, {"Ctrl+Shift+Esc", "Ctrl+Shift+Esc", {29, 42, 1}}, {"Print Screen", "Print Screen", {99}}};
            for (auto &a : all) connect(k->addAction(T(a.en, a.por)), &QAction::triggered, this, [this, &a] {
                for (int c : a.keys) j->wire->key(c, 1);
                for (size_t i = a.keys.size(); i--;) j->wire->key(a.keys[i], 0);
            });
        }
        m->addSeparator();
        auto *g = m->addAction(T("Game mouse", "Mouse de jogo") + "\tCtrl+Alt+Shift+M");
        g->setCheckable(true), g->setChecked(game_), g->setEnabled(may & control::Mouse), g->setToolTip(T("For games that hide the pointer. It turns on by itself when one does.", "Para jogos que escondem o ponteiro. Liga sozinho quando um faz isso."));
        connect(g, &QAction::triggered, this, [this](bool on) { by_hand = true, setFocus(), QTimer::singleShot(0, this, [this, on] { game(on); }); });
        connect(m->addAction((alone ? T("Leave full screen", "Sair da tela cheia") : T("Full screen", "Tela cheia")) + "\tCtrl+Alt+Shift+F"), &QAction::triggered, this, [this] { flip(); });
        connect(m->addAction(T("Mouse and keyboard back here", "Mouse e teclado de volta") + "\tCtrl+Alt+Shift+Z"), &QAction::triggered, this, [this] { QTimer::singleShot(0, this, [this] { command('Z'); }); });
        m->addSeparator();
        connect(m->addAction(T("Leave this PC", "Sair deste PC") + "\tCtrl+Alt+Shift+Q"), &QAction::triggered, this, [this] { command('Q'); });
        connect(m, &QMenu::aboutToHide, this, [this] { QTimer::singleShot(0, this, [this] { if (!ended) window()->activateWindow(), setFocus(); }); }); // the hands go on there
        m->setToolTipsVisible(true), m->popup(tune->mapToGlobal(QPoint(0, tune->height() + 6)));
    }
    void open_bar() { if (!ended && !game_) tip->hide(), bar->show(), place(), hide_bar.start(); }
    void rest() override { if (ended) grab(false); place(), dress(), still_asks(); }
    void wake() override // full screen now, or a window again
    {
        if (ended) return;
        bar->hide(), place(), dress();
        if (alone) say(T("%1 leaves the full screen", "%1 sai da tela cheia").arg("Ctrl+Alt+Shift+F"), 3500);
        else tip->hide();
        still_asks();
    }
    void say(const QString &t, int ms = 3500) { tip->say(t), tip->move(tip->x(), (bar->isHidden() ? tab->height() : bar->y() + bar->height()) + 12), tip->t.start(ms); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter g(this);
        g.fillRect(rect(), alone ? QColor(Qt::black) : look::back);
        if (!picture(g, *j)) return g.setPen(look::soft), g.setFont(sized(font(), 1.05)), g.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, note), void();
        if (!draws()) return;
        const QRectF r = area();
        const QPointF at(r.x() + p.x * r.width(), r.y() + p.y * r.height());
        g.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!p.image.isNull()) { const double z = scale(); g.drawImage(QRectF(at - QPointF(p.hot) * z, QSizeF(p.image.size()) * z), p.image); }
        else g.setRenderHint(QPainter::Antialiasing), g.translate(at), g.setPen(QPen(Qt::black, 1)), g.setBrush(Qt::white), g.drawPolygon(QPolygonF{{0, 0}, {0, 16}, {3.8, 12.6}, {6.4, 18.4}, {9, 17.2}, {6.4, 11.6}, {11.4, 11.2}});
    }

    // --------------------------------------------------------------- the hands
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ShortcutOverride) return e->accept(), true; // no key is taken away on its way
        if (e->type() != QEvent::KeyPress && e->type() != QEvent::KeyRelease) return ScreenView::event(e);
        auto *k = static_cast<QKeyEvent *>(e);
        const bool on = e->type() == QEvent::KeyPress;
        e->accept();
#ifdef Q_OS_WIN
        const int code = control::key_of_windows(k->nativeScanCode());
#else
        const int code = int(k->nativeScanCode()) - 8;
#endif
        if (on || !k->isAutoRepeat()) type(code, k->key() >= Qt::Key_A && k->key() <= Qt::Key_Z ? char('A' + k->key() - Qt::Key_A) : 0, on, k->isAutoRepeat());
        if (on && !held.isActive()) seen = {}, held.start(0);
        return true;
    }
    // A desktop that keeps Alt and Tab for itself also keeps the end of that Alt:
    // what is not held here any more is not held there either.
    void look_at_keys()
    {
        static const struct { int one, two; Qt::KeyboardModifier is; } all[] = {{29, 97, Qt::ControlModifier}, {42, 54, Qt::ShiftModifier}, {56, 56, Qt::AltModifier}, {125, 126, Qt::MetaModifier}};
        const Qt::KeyboardModifiers now = QGuiApplication::queryKeyboardModifiers();
        bool any = false;
        for (auto &a : all) {
            bool is[2];
            { std::lock_guard<std::mutex> g(typing); is[0] = down[a.one], is[1] = down[a.two]; }
            if (!is[0] && !is[1]) { seen &= ~Qt::KeyboardModifiers(a.is); continue; }
            any = true;
            if (now & a.is) seen |= a.is;
            else if (seen & a.is) { if (is[0]) type(a.one, 0, false, false); if (is[1]) type(a.two, 0, false, false); }
        }
        any ? held.start(40) : held.stop();
    }
    void focusInEvent(QFocusEvent *) override { grab(true); }
    void focusOutEvent(QFocusEvent *) override { grab(false); }
    void hideEvent(QHideEvent *) override { grab(false); }
    void leaveEvent(QEvent *) override { if (drawn != draws()) drawn = draws(), update(); }
    void enterEvent(QEnterEvent *) override { if (drawn != draws()) drawn = draws(), update(); }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!holds || !(may & control::Mouse)) return;
        if (game_) {
            if (locked) return; // it comes from the system, see by()
            // here it cannot be held: it is put back in the middle, long before an edge
            const QPoint c = mapToGlobal(rect().center()), n = e->globalPosition().toPoint();
            if (put.isValid() && ((n - c).manhattanLength() < (n - last).manhattanLength())) put.invalidate(), last = c;
            const QPoint d = n - last;
            last = n, to_middle();
            if (!d.isNull()) by(d.x(), d.y());
            return;
        }
        if (const bool b = beside(e->position()); b != out) out = b, drawn = draws(), dress(), update();
        if (out) return;
        aim(e->position());
        // hidden there although I move it: this is a game
        if (waits || !p.apart || p.seen || !e->buttons().testFlag(Qt::NoButton)) return hidden.invalidate();
        if (!hidden.isValid()) hidden.start();
        else if (hidden.elapsed() > 250 + qBound(0, person()["ms"].toInt(), 500) && !by_hand) game(true, true);
    }
    void mousePressEvent(QMouseEvent *e) override { click(e, true); }
    void mouseDoubleClickEvent(QMouseEvent *e) override { click(e, true); }
    void mouseReleaseEvent(QMouseEvent *e) override { click(e, false); }
    void wheelEvent(QWheelEvent *e) override
    {
        e->accept();
        if (!holds || !(may & control::Mouse) || beside(e->position())) return;
        if (!game_) aim(e->position());
        tried(), j->wire->say16('w', qBound(-1200, -e->angleDelta().x(), 1200), qBound(-1200, -e->angleDelta().y(), 1200));
    }
    void contextMenuEvent(QContextMenuEvent *e) override { e->accept(); }

private:
    struct Box { std::mutex lock; std::unique_ptr<control::PadsIn> pads; };
    std::shared_ptr<Box> box = std::make_shared<Box>(); // the thread of the connection may still want them to shake when this is gone
    std::unique_ptr<control::Grip> grip;
    QWindow *of = nullptr;          // the window that it holds
    std::atomic<int> may{0};
    std::atomic<bool> holds{false};
    std::atomic<bool> waits{false}; // whoever sits there does something, and I do nothing
    std::atomic<int> many{0};       // screens there
    int shows = 0;                  // the one that is seen
    QElapsedTimer wish;             // since another one was asked for, until it is there
    std::mutex typing;              // of down and of pads_now
    std::array<bool, control::KeysMost> down{};
    control::PadState pads_now[control::PadsMost];
    unsigned buttons = 0;
    std::atomic<bool> game_{false};
    bool locked = false, by_itself = false, by_hand = false, others = false, drawn = false, asks = false, admin = false, told_wait = false, out = false; // out: the mouse is beside the picture
    int bars = Capture::Open;       // what stops me there
    Qt::KeyboardModifiers seen;     // of Ctrl, Shift, Alt and the key of the system, those that the desktop here confirmed
    QTimer held;                    // looks at them while one is held
    QPointF sent{.5, .5}, rest_;    // where I put the mouse there; what is left of a movement, with that lock
    QPoint last;                    // where it was here, in a game without a lock
    QElapsedTimer put;              // and it is on its way to the middle
    std::atomic<qint64> went{-1000}; // when I moved it
    QElapsedTimer hidden;           // since it is hidden although I do
    bool three() const { return (down[29] || down[97]) && down[56] && (down[42] || down[54]); } // Ctrl, Alt and Shift, with that lock
    static qint64 now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    Capture::Pointer p;
    int wide = 0;
    static int wants_height() { int h = remote::file().value("remote/height", 1080).toInt(); return h == 720 || h == 4320 ? h : 1080; }
    static int wants_speed() { int f = remote::file().value("remote/fps", 60).toInt(); return f == 30 || f == 120 ? f : 60; }
    static int wants_share() { return qBound(0, remote::file().value("remote/share", int(Full)).toInt(), 2); }
    bool mine() const { return holds && may & control::Mouse && now_ms() - went < 400; }
    // In a window there may be room at the sides of the picture, and that is not a
    // part of that PC. Near it an edge is meant, and so it is while a button is held.
    bool beside(QPointF at) const { return !alone && !game_ && !buttons && !area().adjusted(-16, -16, 16, 16).contains(at); }
    // The pointer is drawn in the picture while it is not the one of this mouse.
    bool draws() const { return p.apart && p.seen && (waits || !(holds && may & control::Mouse && !others && !out && underMouse())); }
    double scale() const { const QRectF r = area(); return wide > 0 ? r.width() / wide : 1 / devicePixelRatioF(); } // points here for each one there
    QRect spot(const Capture::Pointer &q) const
    {
        const QRectF r = area();
        const double z = scale();
        const QPointF at(r.x() + q.x * r.width(), r.y() + q.y * r.height());
        return (q.image.isNull() ? QRectF(at, QSizeF(14, 20)) : QRectF(at - QPointF(q.hot) * z, QSizeF(q.image.size()) * z)).toAlignedRect().adjusted(-2, -2, 2, 2);
    }
    void allow() // as that PC lets me
    {
        if (grip) grip->keys(holds && may & control::Keys);
        if (!(may & control::Pad) || box->pads) return;
        std::unique_ptr<control::PadsIn> n(control::PadsIn::make([this](int k, const control::PadState &now) {
            std::lock_guard<std::mutex> g(typing);
            pads_now[k] = now;
            if (holds && may & control::Pad) j->wire->pad(k, now);
        }));
        std::lock_guard<std::mutex> g(box->lock);
        box->pads = std::move(n);
    }
    // while the hands are elsewhere a controller stays plugged in, with nothing pressed
    void still(bool on)
    {
        std::lock_guard<std::mutex> g(typing);
        if (!(may & control::Pad)) return;
        for (int k = 0; k < control::PadsMost; k++) if (control::PadState n = pads_now[k]; n.on) {
            if (on) n = {}, n.on = true;
            j->wire->pad(k, n);
        }
    }
    void let_go()
    {
        { std::lock_guard<std::mutex> g(typing); down.fill(false); }
        buttons = 0, j->wire->say('z');
    }
    void aim(QPointF at)
    {
        const QRectF r = area();
        // the last point here is the last one there: corners and edges do things
        sent = {qBound(0., (at.x() - r.x()) / qMax(1., r.width() - 1), 1.), qBound(0., (at.y() - r.y()) / qMax(1., r.height() - 1), 1.)};
        went = now_ms(), j->wire->say16('m', int(std::lround(sent.x() * 65535)), int(std::lround(sent.y() * 65535)));
        if (waits) others = true; // the pointer there is of somebody else, until I move it again
        else if (std::exchange(others, false) || drawn) drawn = false, dress(), update();
    }
    void to_middle()
    {
        const QPoint c = mapToGlobal(rect().center());
        if ((put.isValid() && !put.hasExpired(60)) || (std::abs(last.x() - c.x()) < width() / 4 && std::abs(last.y() - c.y()) < height() / 4)) return;
        put.start(), QCursor::setPos(c);
    }
    void by(double x, double y) // on Windows from the thread of the mouse
    {
        if (!game_ || !holds) return;
        QPoint n;
        { std::lock_guard<std::mutex> g(typing); rest_ += QPointF(x, y), n = QPoint(int(rest_.x()), int(rest_.y())), rest_ -= n; }
        if (n.isNull()) return;
        went = now_ms(), j->wire->say16('d', qBound(-32768, n.x(), 32767), qBound(-32768, n.y(), 32767));
    }
    void click(QMouseEvent *e, bool on)
    {
        static const Qt::MouseButton five[] = {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton, Qt::BackButton, Qt::ForwardButton};
        const int n = int(std::find(std::begin(five), std::end(five), e->button()) - std::begin(five));
        e->accept();
        if (on && !bar->isHidden()) bar->hide(), rest();
        if (on && beside(e->position())) return;
        if (on && !hasFocus()) setFocus(Qt::MouseFocusReason);
        if (n > 4 || !holds || !(may & control::Mouse) || (!on && !(buttons >> n & 1))) return;
        if (!game_) aim(e->position());
        if (on) tried();
        buttons = on ? buttons | 1u << n : buttons & ~(1u << n), j->wire->say('b', n, on);
    }
    // the pointer here looks like the one there, and as large as it is in the picture
    void dress()
    {
        const bool me = holds && may & control::Mouse;
        if (ended || !me || (out && !game_)) return setCursor(Qt::ArrowCursor);
        if (waits && !game_) return setCursor(Qt::ForbiddenCursor);
        if (game_ || (p.apart && !p.seen)) return setCursor(Qt::BlankCursor);
        if (!p.apart) return setCursor(dot()); // that one is in the picture already
        if (p.image.isNull()) return setCursor(Qt::ArrowCursor);
        const double k = devicePixelRatioF(), z = qMax(scale() * k, 14. * k / p.image.height());
        QPixmap m = QPixmap::fromImage(p.image.scaled(QSize(qMax(2, qRound(p.image.width() * z)), qMax(2, qRound(p.image.height() * z))), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m.setDevicePixelRatio(k), setCursor(QCursor(m, int(p.hot.x() * z / k), int(p.hot.y() * z / k)));
    }
    static QCursor dot()
    {
        QPixmap m(9, 9);
        m.fill(Qt::transparent);
        QPainter g(&m);
        g.setRenderHint(QPainter::Antialiasing), g.setPen(QPen(QColor(0, 0, 0, 200), 1)), g.setBrush(QColor(255, 255, 255, 220)), g.drawEllipse(QPointF(4.5, 4.5), 2.4, 2.4);
        return QCursor(m, 4, 4);
    }
};

// In the properties of a friend: whether that one comes in without a question.
class TrustPage : public QWidget {
public:
    Chats *c;
    const QString id;
    Switch *always = new Switch;
    Abilities *may = new Abilities;
    PadHelp *help = new PadHelp;
    Switch *admin = new Switch;
    QWidget *also = new QWidget;    // with that switch
    QLabel *said = label("", look::soft, .93), *there = label("", look::soft, .95);
    QPushButton *go = button("", false, true);
    TrustPage(Chats *chats, const QString &who) : c(chats), id(who)
    {
        const QString nm = called(friend_of(c->s, id));
        auto *v = new QVBoxLayout(this);
        auto *a = new Card, *b = new Card;
        auto *h = new QHBoxLayout, *k = new QHBoxLayout;
        auto *l = new QVBoxLayout;
        v->setContentsMargins(18, 14, 18, 18), v->setSpacing(10), v->addWidget(a), v->addWidget(b), v->addStretch();
        const QString title = T("Let %1 in without asking", "Deixar %1 entrar sem pedir").arg(nm);
        l->setSpacing(2), l->addWidget(label(title, look::text, 1, true)), l->addWidget(label(T("To use this PC at any time, while it is on with you signed in and the screen unlocked.", "Para usar este PC a qualquer hora, com ele ligado, a sua sessão aberta e a tela desbloqueada."), look::soft, .93));
        h->setSpacing(14), h->addLayout(l, 1), h->addWidget(always, 0, Qt::AlignVCenter), always->setAccessibleName(title);
        auto *w = new QHBoxLayout(also);
        auto *x = new QVBoxLayout;
        const QString as = T("Also as administrator", "Também como administrador");
        x->setSpacing(2), x->addWidget(label(as, look::text, 1, true)), x->addWidget(label(T("Answers when Windows asks for permission, and uses programs of the administrator. Windows asks you first, about elod.exe.", "Responde quando o Windows pede permissão e usa programas de administrador. Antes o Windows pergunta a você, sobre o elod.exe."), look::soft, .93));
        w->setContentsMargins(0, 4, 0, 0), w->setSpacing(14), w->addLayout(x, 1), w->addWidget(admin, 0, Qt::AlignVCenter), admin->setAccessibleName(as);
        a->in->addLayout(h), a->in->addWidget(may), a->in->addWidget(help), a->in->addWidget(also), a->in->addWidget(said), may->hide(), help->hide(), also->hide(), said->hide();
        b->in->addWidget(label(T("The PC of %1", "O PC de %1").arg(nm), look::text, 1, true));
        k->setSpacing(10), k->addWidget(there, 1), k->addWidget(go, 0, Qt::AlignVCenter), b->in->addLayout(k);
        connect(always, &QAbstractButton::clicked, this, [this] { if (always->isChecked()) trust(0); else ask(); });
        may->news = [this] { trust(may->bits()); }, help->changed = [this] { fit(); };
        connect(admin, &QAbstractButton::clicked, this, [this] {
            if (admin->isChecked()) return say({}), c->deny_admin(id, {}); // the service says when it is so
            admin->setEnabled(false), say(T("Answer Windows…", "Responda ao Windows…"));
            c->allow_admin(this, id, {}, [this](bool ok) { admin->setEnabled(true), say(ok ? QString() : T("Windows did not get your yes, so it stays off.", "O Windows não recebeu o seu sim, então fica desligado."), !ok); });
        });
        connect(go, &QPushButton::clicked, this, [this] { c->ask_control(id, go, [this] { c->show(id), window()->close(); }); });
        connect(c->s, &Service::changed, this, &TrustPage::fill);
        fill();
    }
    void ask()
    {
        const QString nm = called(friend_of(c->s, id));
        auto *q = new SureDialog(this, T("Remote access", "Acesso remoto"), T("Let %1 use this PC at any time?", "Deixar %1 usar este PC a qualquer hora?").arg(nm),
            T("Nobody will ask you again, not even when you are away from the PC. With the mouse and the keyboard, %1 can do here all that you can: open, change and delete.\n\nOnly for somebody you would leave alone at this PC. You can turn it off at any time, and Ctrl+F3 at this PC does it at once.",
              "Ninguém vai perguntar de novo, nem quando você estiver longe do PC. Com o mouse e o teclado, %1 pode fazer aqui tudo o que você pode: abrir, mudar e apagar.\n\nSó para quem você deixaria sozinho neste PC. Você pode desligar quando quiser, e o Ctrl+F3 neste PC desliga na hora.").arg(nm),
            T("Let in", "Deixar"), [this] {
                const int b = remote::usual();
                trust(b ? b : int(control::Mouse | control::Keys), true);
            });
        q->setAttribute(Qt::WA_DeleteOnClose), q->setModal(true), q->open();
    }
    void trust(int bits, bool first = false)
    {
        c->s->send(QString("trust %1 %2").arg(id).arg(bits), [w = QPointer<TrustPage>(this), first](const QString &e) {
            if (!w) return;
            if (!e.isEmpty()) return w->say(problem(e), true);
            if (first) Capture::chosen(true); // it is asked again which screens
            if (!first || Capture::asks().isEmpty()) return w->say({});
            // the desktop asks once: now, that somebody is here to answer it
            w->say(T("Answer the question of your desktop now, and it does not come up when your friend does.", "Responda agora à pergunta do seu ambiente, e ela não aparece quando o seu amigo entrar."));
            w->c->settle([w](const QString &bad) { if (w) w->say(bad.isEmpty() ? T("Done. Your desktop does not ask again.", "Pronto. O seu ambiente não pergunta mais.") : bad, !bad.isEmpty()); });
        });
    }
    void say(const QString &t, bool bad = false) { said->setText(t), tint(said, bad ? look::trouble : look::soft), said->setVisible(!t.isEmpty()), fit(); }
    void fit() { if (auto *d = dynamic_cast<FriendDialog *>(window()); d && d->isVisible()) d->fit(); }
    void fill()
    {
        const QJsonObject f = friend_of(c->s, id);
        const int bits = f["trust"].toInt();
        const bool up = f["up"].toBool(), can = f["remote"].toBool(), lets = f["lets"].toBool(), was = !may->isHidden();
        const bool more = bits && remote::has_admin, had = !also->isHidden();
        always->set(bits), may->setVisible(bits), also->setVisible(more), admin->set(f["trust_admin"].toBool());
        if (bits) may->set(bits);
        if (!bits && !said->isHidden()) said->hide();
        const bool helps = help->fill(bits & control::Pad);
        there->setText(!up ? T("Offline now", "Offline agora") : !can ? problem("no_remote") : lets ? T("You come in without asking.", "Você entra sem pedir.") : T("Each time is asked for and accepted there.", "Cada vez é pedida e aceita lá."));
        go->setText(lets ? T("Use this PC", "Usar este PC") : T("Ask for access", "Pedir acesso")), go->setVisible(up && can), go->setEnabled(!c->asked(id));
        if (helps || was == may->isHidden() || more != had) fit();
    }
};
