/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

// The screen of a friend, live. The offer and the answer travel like those of
// a file (chat.h). Then the window of who shares calls the window of who
// watches over TCP, inside the tunnel, and says the password it got. After it:
//   type[1] length[4] body     V the end of a picture, v a part of it before,
//                              A 20 ms of sound, H still here
// and back one 'a' for every picture that was shown. Those answers tell how
// far behind the friend is: the picture gets simpler, or some are left out,
// before it gets late. From 0.16.0 on also 'p', out of sight there, so that a
// group sends nothing until 'r'; older ones go on.
//
// When a friend uses the whole PC (0.25.0) it is the same connection, only that
// the one who uses it does the calling. Then there is also
//                              c the pointer, which is not in the picture
//                              C what may be used, and which screens there are
//                              B a game shakes the controller: which, how strong
// and what comes back is in control.h. Included by chat_ui.h.
#ifdef Q_OS_WIN
#include <ws2tcpip.h>
#else
#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusMessage>
#include <QtDBus/QDBusReply>
#include <netinet/tcp.h>
#endif

// How much of the connection a screen may take. Full goes up to the most that
// the picture can use. The other two stay well under it and step back as soon
// as packets start to wait somewhere, so that a game, a call and the Wi-Fi of
// everybody else at home still fit beside them.
enum Take { Light, Balanced, Full };
struct Budget {
    int take = Full, limit = 0;    // limit: kbit/s for all who watch together, set by the person; 0 is none
    int most(int height, int fps) const // for one who watches
    {
        qint64 h = qMin(height, 2160), m = h * h * 16 / 9 * fps / 1000 / 8 + 2000;
        int k = int(qBound(qint64(3000), m, qint64(40000))) >> (Full - take);
        return limit ? qMin(k, limit) : k;
    }
    int all(int height, int fps) const // together; 0 when nothing holds it
    {
        int k = take == Full ? 0 : 2 * most(height, fps);
        return limit && (!k || limit < k) ? limit : k;
    }
    bool operator==(const Budget &b) const { return take == b.take && limit == b.limit; }
    int each(int height, int fps, int people) const { int a = all(height, fps), m = most(height, fps); return a ? qMin(m, a / qMax(1, people)) : m; }
};

// What goes back to the PC that is being used. Movements that still wait become
// one, and there are at most 250 of them a second; a key or a click never waits.
class Wire {
public:
    void say(const uint8_t *b, int n)
    {
        std::lock_guard<std::mutex> g(lock);
        const bool moves = *b == 'm' || *b == 'd';
        if (!open || waits.size() > 200000) return;
        if (moves && last >= 0 && uint8_t(waits[last]) == *b) {
            auto *o = reinterpret_cast<uint8_t *>(waits.data()) + last;
            if (*b == 'm') memcpy(o, b, size_t(n));
            else for (int k = 1; k < 5; k += 2) control::put16(o + k, qBound(-32768, control::gets16(o + k) + control::gets16(b + k), 32767));
            return;
        }
        last = moves ? int(waits.size()) : -1, urgent |= !moves;
        waits.append(reinterpret_cast<const char *>(b), n), news.notify_one();
    }
    template <class... V> void say(char kind, V... v) { const uint8_t b[] = {uint8_t(kind), uint8_t(v)...}; say(b, int(sizeof b)); }
    void say16(char kind, int x, int y) { uint8_t b[5] = {uint8_t(kind)}; control::put16(b + 1, x), control::put16(b + 3, y), say(b, 5); }
    void key(int code, int how) { uint8_t b[4] = {'k'}; control::put16(b + 1, code), b[3] = uint8_t(how), say(b, 4); }
    void pad(int n, const control::PadState &p) { uint8_t b[15] = {'g', uint8_t(n)}; p.write(b + 2), say(b, 15); }
    void begin() { std::lock_guard<std::mutex> g(lock); open = true; }
    void run(int fd, const Job &j)
    {
        using namespace std::chrono;
        auto next = steady_clock::now();
        while (!j.stop) {
            QByteArray out;
            {
                std::unique_lock<std::mutex> g(lock);
                news.wait_for(g, milliseconds(100), [this] { return !waits.isEmpty() || !open; });
                if (!open) return;
                if (waits.isEmpty()) continue;
                if (!urgent && steady_clock::now() < next) news.wait_until(g, next, [this] { return urgent || !open; });
                out.swap(waits), last = -1, urgent = false;
            }
            next = steady_clock::now() + milliseconds(4);
            if (!move_all(fd, out.data(), out.size(), true, j, 15000)) return end();
        }
    }
    void end() { std::lock_guard<std::mutex> g(lock); open = false, waits.clear(), last = -1, news.notify_all(); }
private:
    std::mutex lock;
    std::condition_variable news;
    QByteArray waits;
    int last = -1; // where the movement at the end begins
    bool open = false, urgent = false;
};
struct ScreenJob : Job {
    // who shares. All of it can change while it goes on
    std::atomic<int> height{1080}, fps{30}; // the most that goes out
    std::atomic<int> share{Full}, limit{0};
    Budget budget() const { Budget b; b.take = share, b.limit = limit; return b; }
    void spend(const Budget &b) { share = b.take, limit = b.limit; }
    std::shared_ptr<Capture> from;     // where the picture comes from
    std::shared_ptr<Capture> source() { std::lock_guard<std::mutex> g(lock); return from; }
    void shows(std::shared_ptr<Capture> c) { std::lock_guard<std::mutex> g(lock); from.swap(c); }
    bool next(Capture::Frame &f, int ms) { auto c = source(); return c ? c->take(f, ms) : (QThread::msleep(3), false); }
    ScreenSound sound;
    std::atomic<bool> away{false};     // who watches: it is out of sight there
    std::atomic<bool> heard{false};    // some sound came
    std::function<void()> first_sound; // and what to do then, in the thread of the interface
    std::atomic<int> kbit{0}, w{0}, h{0}, rate{0}, w_native{0}; // what is going on, for the person
    // who watches: the newest picture, as large as its window
    std::mutex lock;
    QImage image;
    std::atomic<int> view_w{1280}, view_h{720};
    std::atomic<bool> told{false};
    QPointer<QWidget> view;            // only touched by the thread of the interface
    std::atomic<bool> shown{false};    // who shares sees it too, in the window of the chat
    // a PC that is used from far away
    std::shared_ptr<control::Puppet> puppet; // there: what the friend does to it
    std::unique_ptr<Wire> wire;              // here: what I do
    QByteArray facts;                        // what may be used, and more; with the lock
    std::atomic<int> facts_n{0};
    Capture::Pointer pointer;                // with the lock
    int pointer_wide = 0;                    // how many points that screen has across, for the size of the pointer
    std::function<void()> facts_came, pointer_came; // in the thread of the interface
    std::function<void(int, int, int)> shakes;      // from any thread
    void state(const QByteArray &f) { { std::lock_guard<std::mutex> g(lock); if (f == facts) return; facts = f; } facts_n++; }
    // One of each waits for the interface at a time: it looks at the newest, however many come.
    std::atomic<bool> coming[2] = {};
    static void later(const std::shared_ptr<ScreenJob> &me, bool what) // true: the pointer, false: the facts
    {
        if (!me->coming[what].exchange(true)) QMetaObject::invokeMethod(qApp, [w = std::weak_ptr<ScreenJob>(me), what] {
            auto k = w.lock();
            if (!k) return;
            k->coming[what] = false;
            if (auto &f = what ? k->pointer_came : k->facts_came; k->view && f) f();
        }, Qt::QueuedConnection);
    }
    void tell(const std::shared_ptr<ScreenJob> &me)
    {
        if (!told.exchange(true)) QMetaObject::invokeMethod(qApp, [w = std::weak_ptr<ScreenJob>(me)] {
            if (auto k = w.lock()) { k->told = false; if (k->view) k->view->update(); }
        }, Qt::QueuedConnection);
    }
};
static void quick(int fd)
{
    int on = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&on), sizeof on);
}
static qint64 ticks()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// The picture that goes out, small and only ten times a second, for who shares.
// Four points of the large one make each point: the encoder must not wait.
class Mirror {
    qint64 last = 0;
    QImage spare;
public:
    void show(const std::shared_ptr<ScreenJob> &j, const Picture &p)
    {
        qint64 now = ticks();
        if (!j->shown || now - last < 100 || p.w < 2 || p.h < 2) return;
        last = now;
        int w, h;
        fit_picture(p.w, p.h, qMin(j->view_w.load(), 960), qMin(j->view_h.load(), 540), w, h);
        if (w < 2 || h < 2) return;
        if (spare.size() != QSize(w, h)) spare = QImage(w, h, QImage::Format_RGB32);
        if (spare.isNull()) return;
        std::vector<int> xs(size_t(w) * 2);
        for (int x = 0; x < w; x++) xs[size_t(x) * 2] = int((x + .25) * p.w / w) * 4, xs[size_t(x) * 2 + 1] = int((x + .75) * p.w / w) * 4;
        for (int y = 0; y < h; y++) {
            const uint8_t *a = p.data + qint64((y + .25) * p.h / h) * p.stride, *b = p.data + qint64((y + .75) * p.h / h) * p.stride;
            auto *o = reinterpret_cast<QRgb *>(spare.scanLine(y));
            for (int x = 0; x < w; x++) {
                int l = xs[size_t(x) * 2], r = xs[size_t(x) * 2 + 1], c[3];
                for (int k = 0; k < 3; k++) c[k] = (a[l + k] + a[r + k] + b[l + k] + b[r + k]) >> 2;
                o[x] = p.rgb ? qRgb(c[0], c[1], c[2]) : qRgb(c[2], c[1], c[0]);
            }
        }
        { std::lock_guard<std::mutex> g(j->lock); j->image.swap(spare); }
        j->tell(j);
    }
};
// How TCP takes a lost packet. The usual way slows down for each one, as if the
// connection was full: with one lost in a hundred, as over a poor Wi-Fi, a tenth
// of the picture was left. BBR goes by how fast the answers come. But every ten
// seconds it stands still for a quarter of one to measure the way again, which
// is seen; it does not when it begins anew before that. The service brings it
// (elod.c); without it, and on Windows, all stays as the system has it.
class Steady {
#ifdef Q_OS_LINUX
    const int fd;
    bool bbr;
    qint64 since = ticks();
    bool be(const char *how) { return !::setsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, how, socklen_t(strlen(how))); }
public:
    explicit Steady(int s) : fd(s), bbr(be("bbr")) {}
    void look() { if (bbr && ticks() - since > 8000) bbr = be("reno") && be("bbr"), since = ticks(); } // through another one: the same again changes nothing
#else
public:
    explicit Steady(int) {}
    void look() {}
#endif
};
static constexpr int Slice = 16384, Silence = 15000, PictureMost = 8 << 20, PointerMost = 128;

// What goes out: sound first, then the picture in slices, so that a large one
// never holds the sound back.
class Outlet {
public:
    std::atomic<bool> dead{false};
    void sound(const uint8_t *b, int n)
    {
        std::lock_guard<std::mutex> g(lock);
        if (small.size() > 50) small.pop_front(); // a second of it: the connection stopped
        small.push_back(pack('A', reinterpret_cast<const char *>(b), n)), news.notify_one();
    }
    void beat() { std::lock_guard<std::mutex> g(lock); small.push_back(pack('H', nullptr, 0)), news.notify_one(); }
    void tell(char kind, const QByteArray &b) { std::lock_guard<std::mutex> g(lock); if (small.size() < 200) small.push_back(pack(kind, b.constData(), int(b.size()))), news.notify_one(); }
    // only where it is now: what waits is replaced
    void point(const Capture::Pointer &p, int wide) { std::lock_guard<std::mutex> g(lock); pointer = p, across = wide, moved = true, news.notify_one(); }
    void picture(std::vector<uint8_t> &b) { std::lock_guard<std::mutex> g(lock); large.swap(b), at = 0, news.notify_one(); }
    bool idle() { std::lock_guard<std::mutex> g(lock); return at >= large.size(); }
    void run(int fd, ScreenJob &j)
    {
#ifdef Q_OS_WIN
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // the sound goes through here, also while a game takes the whole processor
#endif
        Steady steady(fd);
        while (!j.stop && !dead) {
            steady.look();
            QByteArray out;
            {
                std::unique_lock<std::mutex> l(lock);
                if (!news.wait_for(l, std::chrono::milliseconds(100), [this] { return !small.empty() || moved || at < large.size(); })) continue;
                if (!small.empty()) out = std::move(small.front()), small.pop_front();
                else if (moved) out = where(), moved = false;
                else {
                    size_t n = qMin<size_t>(Slice, large.size() - at);
                    out = pack(at + n == large.size() ? 'V' : 'v', reinterpret_cast<const char *>(large.data() + at), int(n)), at += n;
                }
            }
            if (!move_all(fd, out.data(), out.size(), true, j, Silence)) dead = true;
            else j.done += out.size();
        }
    }
private:
    static QByteArray pack(char type, const char *b, int n)
    {
        QByteArray o(5, type);
        qToBigEndian<quint32>(quint32(n), o.data() + 1);
        return n ? o.append(b, n) : o;
    }
    // flags x y, and when it looks different: how large, its point, how wide the screen is, and the image
    QByteArray where()
    {
        const Capture::Pointer &p = pointer;
        QByteArray b(5, char((p.apart ? 1 : 0) | (p.seen ? 2 : 0)));
        auto *o = reinterpret_cast<uint8_t *>(b.data());
        control::put16(o + 1, int(qBound(0., p.x, 1.) * 65535)), control::put16(o + 3, int(qBound(0., p.y, 1.) * 65535));
        if (p.shape != looks && !p.image.isNull()) {
            QImage i = p.image.convertToFormat(QImage::Format_RGBA8888);
            double k = 1;
            if (i.width() > PointerMost || i.height() > PointerMost) k = double(PointerMost) / qMax(i.width(), i.height()), i = i.scaled(PointerMost, PointerMost, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
            uint8_t h[10];
            const int v[5] = {i.width(), i.height(), qRound(p.hot.x() * k), qRound(p.hot.y() * k), int(across * k)};
            for (int n = 0; n < 5; n++) control::put16(h + 2 * n, qBound(0, v[n], 65535));
            QByteArray raw;
            for (int y = 0; y < i.height(); y++) raw.append(reinterpret_cast<const char *>(i.constScanLine(y)), i.width() * 4);
            const auto z = control::pack_points(reinterpret_cast<const uint8_t *>(raw.constData()), i.width() * i.height());
            b[0] = char(b[0] | 4), b.append(reinterpret_cast<const char *>(h), 10).append(reinterpret_cast<const char *>(z.data()), int(z.size()));
        }
        looks = p.shape;
        return pack('c', b.constData(), int(b.size()));
    }
    std::mutex lock;
    std::condition_variable news;
    std::deque<QByteArray> small;
    std::vector<uint8_t> large;
    size_t at = 0;
    Capture::Pointer pointer;
    int looks = 0, across = 0;
    bool moved = false;
};
// the other end of it. False: this did not come from an Elo
static bool read_pointer(ScreenJob &j, const QByteArray &b)
{
    const auto *o = reinterpret_cast<const uint8_t *>(b.constData());
    if (b.size() < 5) return false;
    QImage i;
    if (o[0] & 4) {
        if (b.size() < 15) return false;
        const int w = control::get16(o + 5), h = control::get16(o + 7);
        if (w < 1 || h < 1 || w > PointerMost || h > PointerMost) return false;
        QByteArray raw(w * h * 4, 0);
        if (!control::unpack_points(o + 15, size_t(b.size() - 15), reinterpret_cast<uint8_t *>(raw.data()), w * h)) return false;
        i = QImage(reinterpret_cast<const uchar *>(raw.constData()), w, h, w * 4, QImage::Format_RGBA8888).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    std::lock_guard<std::mutex> g(j.lock);
    Capture::Pointer &p = j.pointer;
    p.apart = o[0] & 1, p.seen = o[0] & 2, p.x = control::get16(o + 1) / 65535., p.y = control::get16(o + 3) / 65535.;
    if (!i.isNull()) p.image = i, p.hot = QPoint(qMin(control::get16(o + 9), i.width() - 1), qMin(control::get16(o + 11), i.height() - 1)), j.pointer_wide = control::get16(o + 13), p.shape++;
    return true;
}
// How much fits through the connection, learned from the answers.
class Pace {
public:
    int kbit, most;
    int patience = 220; // ms that a picture may be behind; less when the friend moves something in it
    Pace(int top, bool calm_) : most(top), calm(calm_) { kbit = calm ? qMin(most, qMax(1000, most / 2)) : qMin(qMax(4000, most / 4), most); }
    void hold_to(int top) { std::lock_guard<std::mutex> g(lock); most = top, kbit = qMin(kbit, most); } // more people share the same upload now, or fewer
    void other(int k, int top) { std::lock_guard<std::mutex> g(lock); kbit = k, most = top, started = hold = 0, skipped = heard = waited = 0, worst = 0; } // a lighter picture from now on
    // another size or speed, or more or less of the connection. What was learned of it stays, unless the picture was what set the limit
    void change(int top, bool calm_)
    {
        Pace n(top, calm_);
        other(qMin(kbit > most * 9 / 10 ? qMax(kbit, n.kbit) : kbit, n.most), n.most);
        std::lock_guard<std::mutex> g(lock);
        calm = calm_;
    }
    void sent() { std::lock_guard<std::mutex> g(lock); flying.push_back(ticks()); }
    void answered()
    {
        std::lock_guard<std::mutex> g(lock);
        if (flying.empty()) return;
        double t = double(ticks() - flying.front());
        flying.pop_front();
        best = best < 0 ? t : qMin(best + .05, t), worst = qMax(worst, t - best);
        heard++, waited += t - best > 50;
    }
    qint64 oldest() { std::lock_guard<std::mutex> g(lock); return flying.empty() ? 0 : ticks() - flying.front(); }
    // the friend is behind: leave this picture out
    bool late() { std::lock_guard<std::mutex> g(lock); return !flying.empty() && double(ticks() - flying.front()) > qMax(0., best) + patience && ++skipped; }
    // twice a second: true when the rate changed. used: kbit/s that went out
    bool judge(double used)
    {
        std::lock_guard<std::mutex> g(lock);
        int was = kbit;
        qint64 now = ticks();
        if (!started) started = now;
        if (now - started > 1500) { // the first picture is large and says little
            // Calm: down as soon as most pictures wait in a queue, which others at
            // home wait in too. A Wi-Fi that stops for a moment delays only a few.
            bool down = skipped || (calm ? waited * 2 > heard : worst > 160), up = calm ? waited * 4 <= heard : worst < 70;
            if (down) kbit = qMin(most, qMax(300, int(kbit * (skipped > 4 || worst > 400 ? .6 : .8)))), hold = now + 2500;
            else if (now > hold && up && used > kbit * .6) kbit = qMin(most, int(kbit * (calm ? 1.1 : 1.18)) + 50);
        }
        skipped = heard = waited = 0, worst = 0;
        return kbit != was;
    }
private:
    bool calm;
    std::mutex lock;
    std::deque<qint64> flying;
    double best = -1, worst = 0;
    int skipped = 0, heard = 0, waited = 0;
    qint64 started = 0, hold = 0;
};

static Job::End screen_out(const std::shared_ptr<ScreenJob> &job, int fd) // until one of the two ends it
{
    ScreenJob &j = *job;
    Mirror mirror;
    Outlet out;
    int height = j.height, fps = j.fps;
    Budget budget = j.budget();
    Pace pace(budget.most(height, fps), budget.take != Full);
    if (j.puppet) pace.patience = 90;
    bool left = false; // the friend closed the window
    std::atomic<bool> away{false};
    j.sound.send_to([&out](const uint8_t *b, int n) { out.sound(b, n); });
    if (j.puppet) j.puppet->shakes([&out](int n, uint8_t a, uint8_t b) { const char s[3] = {char(n), char(a), char(b)}; out.tell('B', QByteArray(s, 3)); });
    std::thread writer([&] { out.run(fd, j); }), reader([&] {
        char b[512];
        while (!j.stop && !out.dead) {
            qint64 n = take(fd, b, sizeof b);
            if (n < 0 && later()) continue;
            if (n <= 0) left = true, out.dead = true;
            else if (!j.puppet) { for (qint64 i = 0; i < n; i++) if (b[i] == 'a') pace.answered(); }
            else if (!j.puppet->feed(reinterpret_cast<const uint8_t *>(b), size_t(n), [&](char k) { if (k == 'a') pace.answered(); else away = k == 'p'; })) out.dead = true;
        }
        if (j.puppet) j.puppet->release(); // nothing stays pressed here
    });
    std::shared_ptr<Capture> used;
    int told = 0;
    auto follow = [&] { // which screen it is can change meanwhile, with its mouse and its pointer
        if (auto c = j.source(); c != used) {
            if (used) used->pointer_to({});
            used = c, j.puppet->use(c ? c->hands() : nullptr);
            if (c) c->pointer_to([&out, w = &j.w_native](const Capture::Pointer &p) { out.point(p, *w); });
        }
        if (int n = j.facts_n; n != told) { std::lock_guard<std::mutex> g(j.lock); told = n, out.tell('C', j.facts); }
    };
    VideoEncoder enc;
    Capture::Frame frame;
    std::vector<uint8_t> bytes;
    double gap = 1000. / fps, due = 0;
    qint64 start = ticks(), judged = start, beat = start, moved = start, sum = 0;
    int polish = 0, count = 0;
    bool have = false, fresh = false, ok = true;
    enc.goal(height, fps, pace.kbit);
    while (!j.stop && !out.dead && ok) {
        if (j.puppet) follow();
        if (bool same = height == j.height && fps == j.fps; !same || !(budget == j.budget())) { // chosen meanwhile
            height = j.height, fps = j.fps, budget = j.budget();
            pace.change(budget.most(height, fps), budget.take != Full);
            if (same) enc.rate(pace.kbit);
            else gap = 1000. / fps, due = 0, enc.goal(height, fps, pace.kbit), fresh = have, polish = 0; // the next one is a full picture
        }
        qint64 now = ticks() - start;
        if (double(now) < due) { QThread::usleep(ulong(qMin(due - double(now), 8.) * 1000)); continue; }
        if (j.next(frame, have && !fresh ? 40 : fresh ? 0 : 100)) have = fresh = true, polish = 0, moved = ticks(), j.w_native = frame.p.w, mirror.show(job, frame.p);
        now = ticks();
        if (now - judged >= 500) {
            j.kbit = int(sum * 8 / (now - judged)), j.rate = int(count * 1000 / (now - judged));
            if (pace.judge(double(j.kbit))) enc.rate(pace.kbit);
            judged = now, sum = count = 0;
        }
        if (now - beat > 1000) beat = now, out.beat();
        if (pace.oldest() > Silence) break;
        // still for a moment: the same picture again, better each time
        bool again = !fresh && have && polish < 10 && now - moved > 120;
        if (!fresh && !again) continue;
        if (away || !out.idle() || pace.late()) { QThread::msleep(3); continue; }
        bool full;
        ok = fresh ? enc.encode(frame.p, now - start, bytes, full) : enc.again(now - start, bytes, full);
        if (again) polish++;
        fresh = false, due = qMax(due + gap, double(now - start) - gap);
        if (bytes.empty()) continue;
        j.w = enc.width(), j.h = enc.height(), sum += qint64(bytes.size()), count++;
        pace.sent(), out.picture(bytes);
    }
    out.dead = true;
    j.sound.send_to({});
    if (used) used->pointer_to({});
    writer.join(), reader.join();
    if (j.puppet) j.puppet->use({}), j.puppet->allow(0), j.puppet->shakes({});
    hang_up(fd);
    return left ? Job::Fine : Job::Broken;
}
static Job::End send_screen(const std::shared_ptr<ScreenJob> &job, quint32 to, quint16 port)
{
    int fd = reach(*job, to, port);
    if (fd < 0) return Job::Broken;
    quick(fd);
    if (!move_all(fd, job->token.data(), job->token.size(), true, *job)) return hang_up(fd), Job::Broken;
    return screen_out(job, fd);
}
// this PC, for the friend who asked: who asked is the one who calls
static Job::End serve_screen(const std::shared_ptr<ScreenJob> &job, int door, quint32 from)
{
    int fd = let_in(*job, door, from);
    if (fd < 0) return Job::Broken;
    quick(fd);
    return screen_out(job, fd);
}

// The same for a group. The picture is compressed once and goes straight to
// each one who watches. Whoever cannot keep up with it gets a lighter one, made
// only while somebody needs it, so that a poor connection spoils nobody else's.
struct Crowd {
    enum { Most = 8 };
    struct Ask { quint32 to; quint16 port; QByteArray token; };
    std::mutex lock;
    std::vector<Ask> asks;
    std::atomic<int> watching{0};
};
class Seat {
public:
    Outlet out;
    Pace pace;
    std::atomic<bool> ready{false}, away{false}; // away: out of sight there, it gets nothing
    bool lost = true;               // needs a full picture before anything else
    int lane = 0, falls = 0;
    qint64 at = 0, slow = 0, fine = 0;
    Seat(ScreenJob &j, const Crowd::Ask &a, bool room, int people) : pace(j.budget().each(j.height, j.fps, people), j.share != Full)
    {
        work = std::thread([this, &j, a, room] {
            int fd = reach(j, a.to, a.port);
            QByteArray t = a.token;
            if (fd < 0) { out.dead = true; return; }
            quick(fd);
            if (room && t.size() == 16 && move_all(fd, t.data(), t.size(), true, j)) {
                ready = true;
                std::thread writer([&] { out.run(fd, j); });
                char b[64];
                while (!j.stop && !out.dead) {
                    qint64 n = take(fd, b, sizeof b);
                    if (n < 0 && later()) continue;
                    if (n <= 0) out.dead = true; // closed the window
                    for (qint64 i = 0; i < n; i++) if (b[i] == 'a') pace.answered(); else if (b[i] == 'p' || b[i] == 'r') away = b[i] == 'p';
                }
                out.dead = true, writer.join();
            }
            hang_up(fd), out.dead = true;
        });
    }
    ~Seat() { out.dead = true, work.join(); }
    bool free() { return out.idle() && !pace.late(); }
private:
    std::thread work;
};
// One of the two pictures: the full one, and the light one.
struct Lane {
    VideoEncoder enc;
    int which, height, fps, kbit, polish = 0, count = 0;
    Budget budget;
    double due = 0;
    qint64 sum = 0;
    bool fresh = false;
    Lane(int n, const ScreenJob &j) : which(n), height(n ? qMin(j.height.load(), 720) : j.height.load()), fps(n ? qMin(j.fps.load(), 30) : j.fps.load()), budget(j.budget())
    {
        kbit = n ? 1200 : Pace(budget.most(height, fps), budget.take != Full).kbit, enc.goal(height, fps, kbit);
    }
    bool differs(const ScreenJob &j) const { return height != j.height || fps != j.fps; }
    // of the full one: another size, or only more or less of the connection
    void change(const ScreenJob &j)
    {
        bool same = !differs(j);
        height = j.height, fps = j.fps, budget = j.budget(), kbit = qMin(kbit, budget.most(height, fps));
        if (same) enc.rate(kbit);
        else due = 0, polish = 0, enc.goal(height, fps, kbit);
    }
    // true when it did something
    bool step(std::vector<std::unique_ptr<Seat>> &seats, const Capture::Frame &frame, qint64 now, qint64 still, bool &ok)
    {
        if (double(now) < due) return false;
        int can = 0, wait = 0, all = 0;
        bool full = false;
        for (auto &s : seats) if (s->ready && s->lane == which) {
            if (s->away) { s->lost = true, s->at = 0; continue; } // back with a full picture
            bool free = s->free();
            all++;
            if (s->lost) { if (free && now >= s->at) full = true; continue; }
            if (free) { s->slow = 0, can++; if (now - s->fine > 20000) s->falls = 0; continue; }
            if (!s->slow) s->slow = now;
            if (now - s->slow < (which ? 1500 : 120)) wait++; // a hiccup; the light one goes at the pace of the slowest
            else fell(*s, now);
        }
        bool again = !fresh && (full || (polish < 10 && still > 120));
        if (!all || (!fresh && !again) || wait || (!can && !full)) return false;
        if (full) enc.restart();
        bool key;
        // one that only starts now has nothing to do again
        ok = fresh || !enc.width() ? enc.encode(frame.p, now, bytes, key) : enc.again(now, bytes, key);
        if (!ok) return true;
        polish = fresh ? 0 : polish + 1, fresh = false;
        const double gap = 1000. / fps;
        due = qMax(due + gap, double(now) - gap);
        if (bytes.empty()) return true;
        sum += qint64(bytes.size()), count++;
        for (auto &s : seats) if (s->ready && !s->away && s->lane == which) {
            if (s->lost ? !key || now < s->at || !s->out.idle() : !s->out.idle()) {
                if (!s->lost) fell(*s, now); // became busy just now: it misses this one
                continue;
            }
            if (s->lost) s->lost = false, s->slow = 0, s->fine = now;
            copy = bytes, s->pace.sent(), s->out.picture(copy);
        }
        return true;
    }
    // twice a second. The full picture follows the middle one, the better of
    // two: a slow upload here slows them all. The light one follows the slowest.
    void judge(std::vector<std::unique_ptr<Seat>> &seats, qint64 ms, ScreenJob &j)
    {
        int used = int(sum * 8 / ms), people = 0;
        std::vector<int> all;
        for (auto &s : seats) people += s->ready && !s->away;
        // both pictures come out of one budget
        for (auto &s : seats) if (s->ready && s->lane == which) s->pace.hold_to(qMin(budget.most(height, fps), budget.each(j.height, j.fps, people)));
        for (auto &s : seats) if (s->ready && s->lane == which) s->pace.judge(double(used)), all.push_back(s->pace.kbit);
        if (!all.empty()) {
            std::sort(all.begin(), all.end(), std::greater<int>());
            if (int k = which ? all.back() : all[(all.size() - 1) / 2]; k != kbit) enc.rate(kbit = k);
            if (!which || std::none_of(seats.begin(), seats.end(), [](auto &s) { return s->ready && !s->lane; }))
                j.kbit = used, j.rate = int(count * 1000 / ms), j.w = enc.width(), j.h = enc.height();
        }
        sum = count = 0;
    }
private:
    std::vector<uint8_t> bytes, copy;
    void fell(Seat &s, qint64 now)
    {
        s.lost = true, s.slow = 0, s.fine = now, s.falls++;
        s.at = now + (s.falls < 2 ? 300 : 2000);
        if (!which && s.falls >= 2) s.lane = 1, s.falls = 0, s.at = now, s.pace.other(1200, budget.most(720, 30));
    }
};
static Job::End send_crowd(const std::shared_ptr<ScreenJob> &job, Crowd &crowd)
{
    ScreenJob &j = *job;
    Mirror mirror;
    std::mutex lock; // of the list, for the thread of the sound
    std::vector<std::unique_ptr<Seat>> seats;
    j.sound.send_to([&](const uint8_t *b, int n) { std::lock_guard<std::mutex> g(lock); for (auto &s : seats) if (s->ready && !s->away) s->out.sound(b, n); });
    Lane full(0, j);
    std::unique_ptr<Lane> light;
    Capture::Frame frame;
    qint64 start = ticks(), judged = start, beat = start, moved = start;
    bool have = false, ok = true;
    while (!j.stop && ok) {
        std::vector<Crowd::Ask> asks;
        { std::lock_guard<std::mutex> g(crowd.lock); asks.swap(crowd.asks); }
        for (auto &a : asks) {
            auto s = std::make_unique<Seat>(j, a, seats.size() < Crowd::Most, int(seats.size()) + 1);
            std::lock_guard<std::mutex> g(lock);
            seats.push_back(std::move(s));
        }
        std::vector<std::unique_ptr<Seat>> gone; // ends outside of the lock
        {
            std::lock_guard<std::mutex> g(lock);
            for (auto s = seats.begin(); s != seats.end();) if ((*s)->out.dead || (*s)->pace.oldest() > Silence) gone.push_back(std::move(*s)), s = seats.erase(s); else ++s;
        }
        gone.clear();
        if (bool size = full.differs(j), spend = !(full.budget == j.budget()); size || spend) { // chosen meanwhile
            full.change(j);
            if (size) full.fresh = have, light.reset();
            else if (light) light->budget = full.budget;
            for (auto &s : seats) if (!s->lane || spend)
                s->pace.change(qMin(s->lane ? full.budget.most(720, 30) : full.budget.most(full.height, full.fps), full.budget.each(full.height, full.fps, int(seats.size()))), full.budget.take != Full);
        }
        int ready = 0;
        bool slow = false, away = false;
        for (auto &s : seats) if (s->ready) away |= s->away, ready += !s->away, slow |= s->lane && !s->away;
        crowd.watching = ready;
        if (slow && !light) light = std::make_unique<Lane>(1, j);
        else if (!slow) light.reset();
        // a new picture is taken only when one can go out, so that it is the newest
        qint64 now = ticks() - start;
        double due = light ? qMin(full.due, light->due) : full.due;
        if (!ready || double(now) >= due) {
            if (j.next(frame, ready ? 0 : 100)) {
                have = full.fresh = true, full.polish = 0, moved = ticks(), mirror.show(job, frame.p);
                if (light) light->fresh = true, light->polish = 0;
            }
        }
        now = ticks();
        if (now - beat > (away ? 250 : 1000)) { beat = now; for (auto &s : seats) if (s->ready) s->out.beat(); } // to each beat one who was away can say that it is back
        if (!ready) { j.kbit = j.rate = 0, judged = now, full.sum = full.count = 0; continue; }
        if (now - judged >= 500) {
            full.judge(seats, now - judged, j);
            if (light) light->judge(seats, now - judged, j);
            judged = now;
        }
        bool did = have && full.step(seats, frame, now - start, now - moved, ok);
        if (have && ok && light) did |= light->step(seats, frame, ticks() - start, now - moved, ok);
        if (!did) QThread::usleep(1000);
    }
    crowd.watching = 0;
    j.sound.send_to({});
    for (auto &s : seats) s->out.dead = true;
    seats.clear();
    return Job::Fine;
}

static Job::End screen_in(const std::shared_ptr<ScreenJob> &job, int fd)
{
    ScreenJob &j = *job;
    VideoDecoder dec;
    std::thread wire;
    if (j.wire) j.wire->begin(), wire = std::thread([&j, fd] { j.wire->run(fd, j); });
    auto say = [&](char c) { return j.wire ? (j.wire->say(c), true) : move_all(fd, &c, 1, true, j, Silence); };
    QByteArray body;
    std::vector<uint8_t> picture;
    QElapsedTimer second;
    int shown = 0;
    qint64 sum = 0;
    QSize drawn;
    QImage spare; // the one before, to be painted over
    bool away = false; // what the other side knows
    Job::End r = Job::Broken;
    auto draw = [&] {
        int w, h;
        fit_picture(dec.width(), dec.height(), j.view_w, j.view_h, w, h);
        if (w < 2 || h < 2) return;
        if (spare.size() != QSize(w, h)) spare = QImage(w, h, QImage::Format_RGB32);
        if (spare.isNull() || !dec.draw(spare.bits(), int(spare.bytesPerLine()), w, h)) return;
        drawn = QSize(j.view_w, j.view_h), j.w = dec.width(), j.h = dec.height();
        { std::lock_guard<std::mutex> g(j.lock); j.image.swap(spare); }
        j.tell(job);
    };
    for (second.start(); !j.stop;) {
        char head[5];
        if (!move_all(fd, head, 5, false, j, Silence, &r)) break;
        quint32 n = qFromBigEndian<quint32>(head + 1);
        if (n > (*head == 'v' || *head == 'V' ? 65536u : *head == 'c' ? 15u + PointerMost * PointerMost * 5 : 4096u)) break;
        body.resize(int(n));
        if (n && !move_all(fd, body.data(), n, false, j, Silence)) break;
        j.done += n + 5, sum += n + 5;
        if (*head == 'A') {
            j.sound.receive(reinterpret_cast<const uint8_t *>(body.constData()), int(n));
            if (!j.heard.exchange(true)) QMetaObject::invokeMethod(qApp, [w = std::weak_ptr<ScreenJob>(job)] { if (auto k = w.lock()) if (k->view && k->first_sound) k->first_sound(); }, Qt::QueuedConnection);
        }
        else if (*head == 'v' || *head == 'V') {
            if (picture.size() + n > size_t(PictureMost)) break;
            picture.insert(picture.end(), body.constBegin(), body.constEnd());
            if (*head == 'V') {
                bool ok = dec.decode(picture.data(), picture.size());
                picture.clear();
                if (!ok) break;
                if (away) drawn = {};
                else draw();
                shown++;
                if (!say('a')) break;
            }
        } else if (*head == 'c') {
            if (!read_pointer(j, body)) break;
            ScreenJob::later(job, true);
        } else if (*head == 'C') {
            j.state(body), ScreenJob::later(job, false);
        } else if (*head == 'B' && n >= 3) {
            if (j.shakes) j.shakes(uint8_t(body[0]), uint8_t(body[1]), uint8_t(body[2]));
        } else if (*head == 'H' && !away && drawn != QSize(j.view_w, j.view_h)) draw(); // nothing moves there, but the window here changed
        if (away != j.away && (away = !away, !say(away ? 'p' : 'r'))) break;
        if (qint64 t = second.elapsed(); t >= 1000) j.rate = int(shown * 1000 / t), j.kbit = int(sum * 8 / t), shown = 0, sum = 0, second.restart();
    }
    if (j.wire) j.wire->end(), wire.join();
    hang_up(fd);
    return r;
}
static Job::End watch_screen(const std::shared_ptr<ScreenJob> &job, int door, quint32 from)
{
    int fd = let_in(*job, door, from);
    if (fd < 0) return Job::Broken;
    quick(fd);
    return screen_in(job, fd);
}
// the PC of a friend, who said yes and waits for the call
static Job::End use_screen(const std::shared_ptr<ScreenJob> &job, quint32 to, quint16 port)
{
    int fd = reach(*job, to, port);
    if (fd < 0) return Job::Broken;
    quick(fd);
    if (!move_all(fd, job->token.data(), job->token.size(), true, *job)) return hang_up(fd), Job::Broken;
    return screen_in(job, fd);
}

// The PC does not go to sleep, nor lock itself, while somebody watches.
class Awake {
#ifdef Q_OS_WIN
public:
    static int &all() { static int n = 0; return n; }
    explicit Awake(const QString & = {}) { if (!all()++) SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED); }
    ~Awake() { if (!--all()) SetThreadExecutionState(ES_CONTINUOUS); }
#else
    std::shared_ptr<uint> cookie = std::make_shared<uint>(0);
    static QDBusMessage call(const char *m) { return QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", m); }
public:
    explicit Awake(const QString &why = T("Watching the screen of a friend", "Assistindo à tela de um amigo"))
    {
        auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call("Inhibit") << QString("Elo") << why), qApp);
        QObject::connect(w, &QDBusPendingCallWatcher::finished, w, [w, k = std::weak_ptr<uint>(cookie)] {
            QDBusPendingReply<uint> r = *w;
            w->deleteLater();
            if (r.isError()) return;
            if (auto c = k.lock()) *c = r.value();
            else QDBusConnection::sessionBus().asyncCall(call("UnInhibit") << r.value());
        });
    }
    ~Awake() { if (*cookie) QDBusConnection::sessionBus().asyncCall(call("UnInhibit") << *cookie); }
#endif
};

static QString minutes(qint64 s) { return s < 3600 ? QString("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0')) : QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0')); }

// The list of sounds looks who plays each time that it opens.
class Sounds : public Choice {
public:
    std::function<void()> look;
    void showPopup() override { if (look) look(); Choice::showPopup(); }
};
// What to show, how, and with which sound. Also of what goes out already: then
// the quality and the sound change with a click, without stopping it.
class ShareDialog : public QDialog {
public:
    std::function<void(const Capture::Want &, int height, bool other)> go; // other: a screen or window that does not go out yet
    static constexpr int Heights[] = {720, 1080, 4320}, Speeds[] = {15, 30, 60, 120};
    Capture::Want want;       // what goes out now
    const bool live;
    Pick *size = new Pick({"720p", "1080p", T("Native", "Nativa")}), *speed = new Pick({"15 fps", "30 fps", "60 fps", "120 fps"});
    Pick *take = new Pick({T("Light", "Econômica"), T("Balanced", "Equilibrada"), T("Full", "Máxima")});
    QLabel *use = label("", look::soft, .93), *cost = label("", look::soft, .93);
    QComboBox *limit = new QComboBox;
    QPushButton *yes = button("", true), *no = button("");
    const bool group;
#ifdef Q_OS_WIN
    QListWidget *list = new QListWidget;
    std::vector<Capture::Target> all;
#endif
    Sounds *sound = new Sounds;
    std::vector<Hearing::Program> programs;
    int kind = -1;            // whether the list of sounds is the one of a window
    static QSettings &file() { static QSettings f("elo", "elo"); return f; }
    static constexpr int Limits[] = {0, 2, 5, 10, 20, 50}; // Mbit/s, for all who watch
    static Budget budget() { Budget b; b.take = qBound(0, file().value("screen/take", int(Full)).toInt(), 2), b.limit = qBound(0, file().value("screen/limit", 0).toInt(), 1000) * 1000; return b; }
    ShareDialog(QWidget *p, const QString &who, const Capture::Want *now = nullptr, int height = 0) : QDialog(p), want(now ? *now : Capture::Want()), live(now), group(who.isEmpty())
    {
        setWindowTitle(live ? T("Change what you share", "Trocar o que você mostra") : T("Share screen", "Compartilhar tela"));
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(18, 18, 18, 18), v->setSpacing(12);
        v->addWidget(label(live ? T("It changes at once and goes on: nobody has to click Watch again.", "Muda na hora e continua: ninguém precisa clicar em Assistir de novo.")
                         : who.isEmpty() ? T("Whoever in the group clicks Watch sees it. It goes straight to each of them, encrypted, so each one uses upload.", "Vê quem do grupo clicar em Assistir. Vai direto para cada um, criptografado, então cada pessoa usa upload.")
                                         : T("%1 sees it after accepting. Everything goes straight to that PC, encrypted.", "%1 vê depois de aceitar. Tudo vai direto para esse PC, criptografado.").arg(who), look::soft, .95));
#ifdef Q_OS_WIN
        list->setViewMode(QListView::IconMode), list->setIconSize({168, 95}), list->setGridSize({184, 132}), list->setResizeMode(QListView::Adjust), list->setMovement(QListView::Static), list->setUniformItemSizes(true), list->setWordWrap(false), list->setTextElideMode(Qt::ElideRight), list->setMinimumHeight(146);
        all = Capture::targets();
        for (const auto &t : all) {
            QPixmap m(168, 95);
            m.fill(QColor(0x0d, 0x0e, 0x10));
            if (!t.picture.isNull()) {
                QPainter g(&m);
                QImage i = t.picture.scaled(m.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                g.drawImage((m.width() - i.width()) / 2, (m.height() - i.height()) / 2, i);
            }
            auto *i = new QListWidgetItem(QIcon(m), t.name, list);
            i->setToolTip(t.name);
            if (live ? t.id == want.target : list->count() == 1) list->setCurrentItem(i);
        }
        connect(list, &QListWidget::itemSelectionChanged, this, &ShareDialog::fill);
        connect(list, &QListWidget::itemDoubleClicked, this, [this] { done_(); });
        v->addWidget(list, 1);
#endif
        auto *c = new Card;
        c->in->addWidget(label(T("Picture", "Imagem"), look::text, 1, true)), c->in->addWidget(size), c->in->addWidget(speed), c->in->addWidget(use);
        c->in->addSpacing(4), c->in->addLayout([this] {
            auto *h = new QHBoxLayout;
            h->addWidget(label(T("Connection", "Conexão"), look::text, 1, true), 1), h->addWidget(limit);
            return h;
        }()), c->in->addWidget(take), c->in->addWidget(cost);
        for (int m : Limits) limit->addItem(m ? T("Up to ", "Até ") + QString::number(m) + " Mbit/s" : T("No limit", "Sem limite"), m);
        limit->setCurrentIndex(qMax(0, limit->findData(budget().limit / 1000))), limit->setAccessibleName(T("Most upload for all who watch, together", "Máximo de upload para todos que assistem, juntos")), limit->setToolTip(limit->accessibleName());
        connect(limit, &QComboBox::activated, this, [this] { file().setValue("screen/limit", limit->currentData().toInt()), fill(), at_once(); });
        take->g->button(budget().take)->setChecked(true);
        c->in->addSpacing(4), v->addWidget(c);
        int fps = live ? want.fps : file().value("screen/fps", file().value("screen/speed", 0).toInt() ? 60 : 30).toInt(); // screen/speed is from before 0.11.0
        size->g->button(live ? qMax(0, int(std::find(std::begin(Heights), std::end(Heights), height) - Heights) % 3) : qBound(0, file().value("screen/size", 1).toInt(), 2))->setChecked(true);
        speed->g->button(qMax(0, int(std::find(std::begin(Speeds), std::end(Speeds), fps) - Speeds) % 4))->setChecked(true);
        for (auto *g : {size->g, speed->g, take->g}) connect(g, &QButtonGroup::idClicked, this, [this] { fill(), at_once(); });
        c->in->addWidget(label(T("Sound", "Som"), look::text, 1, true)), c->in->addWidget(sound);
        sound->setAccessibleName(T("Sound", "Som"));
        sound->look = [this] { sounds(); };
#ifdef Q_OS_WIN
        resize(620, fits(this, 690));
#else
        c->in->addWidget(label(live ? T("For another screen or window your desktop asks again which one.", "Para outra tela ou janela, o seu ambiente pergunta de novo qual é.")
                                    : T("Your desktop now asks which screen or window to show.", "O seu ambiente vai perguntar qual tela ou janela mostrar."), look::soft, .93));
        resize(410, 10);
#endif
        connect(sound, &QComboBox::activated, this, [this] { remember(), at_once(); });
        auto *b = new QHBoxLayout;
        no->setText(live ? T("Close", "Fechar") : T("Cancel", "Cancelar"));
        b->setSpacing(8), b->addWidget(no, 1), b->addWidget(yes, live ? 2 : 1), v->addLayout(b);
        connect(no, &QPushButton::clicked, this, &QDialog::reject);
        connect(yes, &QPushButton::clicked, this, &ShareDialog::done_);
        fill(), (live ? no : yes)->setFocus();
    }
    // the last choice, where it makes sense
    QString usual() const
    {
        if (!file().value("screen/sound", true).toBool()) return {};
        if (kind == 1) return Hearing::Window;
        QString p = file().value("screen/program").toString();
        if (std::any_of(programs.begin(), programs.end(), [&](const auto &x) { return x.key == p; })) return p;
        return file().value("screen/talk", false).toBool() ? Hearing::All : Hearing::NoTalk;
    }
    // what can be heard now. The chosen one stays, also when that program is silent now
    void sounds(bool again = true)
    {
        auto had = std::exchange(programs, Hearing::programs());
        QString is = again ? sound->currentData().toString() : live ? want.sound : usual();
        auto add = [this](const QString &text, const QString &key, const QString &tip = {}) { sound->addItem(text, key), sound->setItemData(sound->count() - 1, tip, Qt::ToolTipRole); };
        sound->clear();
        if (kind == 1) add(T("Only this program", "Só este programa"), Hearing::Window);
        add(T("This PC, without the talk apps", "Este PC, sem os apps de conversa"), Hearing::NoTalk, T("Leaves out Discord, Vesktop, Fluxer, Element and others like them, so that nobody there hears their own voice. In a browser they cannot be told apart.",
                "Deixa de fora Discord, Vesktop, Fluxer, Element e parecidos, para ninguém lá ouvir a própria voz. No navegador não dá para separar."));
        add(T("The whole PC, without this call", "O PC inteiro, sem esta chamada"), Hearing::All
#ifdef Q_OS_WIN
            , T("Also the talk apps, but Windows may keep the voices of their calls to itself.", "Também os apps de conversa, mas o Windows pode não entregar as vozes das chamadas deles.")
#endif
        );
        for (const auto &p : programs) add(T("Only %1", "Só %1").arg(p.name), p.key);
        if (sound->findData(is) < 0 && !is.isEmpty() && is != Hearing::Window) {
            auto x = std::find_if(had.begin(), had.end(), [&](const auto &p) { return p.key == is; });
            if (x != had.end()) programs.push_back(*x);
            add(T("Only %1", "Só %1").arg(x != had.end() ? x->name : is), is);
        }
        add(T("No sound", "Sem som"), QString());
        sound->setCurrentIndex(qMax(0, sound->findData(is)));
    }
    void remember()
    {
        QString w = sound->currentData().toString();
        file().setValue("screen/sound", !w.isEmpty());
        if (w == Hearing::Window || w.isEmpty()) return;
        file().setValue("screen/program", w == Hearing::All || w == Hearing::NoTalk ? QString() : w);
        if (w == Hearing::All || w == Hearing::NoTalk) file().setValue("screen/talk", w == Hearing::All);
    }
    void fill()
    {
        const QString uses[] = {T("Light, for texts and slides.", "Leve, para textos e apresentações."), T("Good for almost everything.", "Bom para quase tudo."), T("Smooth, for videos and games.", "Fluido, para vídeos e jogos."),
                                T("For games, on a screen of 120 Hz or more.", "Para jogos, em tela de 120 Hz ou mais.")};
        use->setText(uses[speed->g->checkedId()]);
        QSize real = screen()->size() * screen()->devicePixelRatio(); // the native size, before the person chose which screen
        int h = qMin(Heights[size->g->checkedId()], qMin(real.width(), real.height())), fps = Speeds[speed->g->checkedId()];
        Budget b = budget();
        b.take = take->g->checkedId();
        auto mbit = [](int k) { return QLocale().toString(k / 1000., 'f', k < 9950 && k % 1000 >= 50 ? 1 : 0); };
        int one = b.most(h, fps), all = b.all(h, fps);
        cost->setText((!group ? T("Uses up to %1 Mbit/s of your upload.", "Usa até %1 Mbit/s do seu upload.").arg(mbit(one))
                       : all ? T("Up to %1 Mbit/s for each one, and %2 in all.", "Até %1 Mbit/s por pessoa e %2 no total.").arg(mbit(one), mbit(all))
                             : T("Up to %1 Mbit/s for each one who watches.", "Até %1 Mbit/s por pessoa que assiste.").arg(mbit(one))) + " " +
                      (b.take == Full ? T("It can fill the connection.", "Pode encher a conexão.") : T("Leaves room for the rest.", "Deixa folga.")));
        int w = want.window;
#ifdef Q_OS_WIN
        const Capture::Target *t = chosen();
        yes->setText(live ? T("Show this one", "Mostrar esta") : T("Share", "Compartilhar")), yes->setEnabled(t && !(live && t->id == want.target));
        if (!live) w = t && t->window;
#else
        yes->setText(live ? T("Another screen or window…", "Outra tela ou janela…") : T("Choose…", "Escolher…"));
#endif
        if (w != kind) kind = w, sounds(false);
    }
#ifdef Q_OS_WIN
    const Capture::Target *chosen() const { int at = list->currentRow(); return at >= 0 && !list->selectedItems().isEmpty() ? &all[size_t(at)] : nullptr; }
#endif
    void showEvent(QShowEvent *e) override
    {
#ifndef Q_OS_WIN
        fit_to(this);
#endif
        QDialog::showEvent(e);
    }
    int asked() // what is chosen here, into want
    {
        want.fps = Speeds[speed->g->checkedId()], want.sound = sound->currentData().toString();
        file().setValue("screen/size", size->g->checkedId()), file().setValue("screen/fps", want.fps), file().setValue("screen/take", take->g->checkedId());
        return Heights[size->g->checkedId()];
    }
    void at_once() { if (live && go) { int height = asked(); go(want, height, false); } }
    void done_()
    {
#ifdef Q_OS_WIN
        const Capture::Target *t = chosen();
        if (!yes->isEnabled() || !t) return;
        want.target = t->id, want.window = t->window;
        if (live && !t->window && sound->currentData() == Hearing::Window) kind = 0, sounds(false), sound->setCurrentIndex(sound->findData(usual())); // of the program of a window, but this is none
#endif
        int height = asked();
        remember();
        auto f = go;
        auto w = want;
        accept();
        if (f) f(w, height, true);
    }
};
