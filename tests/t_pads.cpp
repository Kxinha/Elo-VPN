// Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The controllers on Linux, from the one in the hand to the one that a game sees:
// t_pads [ELOD]. The first are made with uinput and look like real ones, so this
// wants somebody who may use /dev/uinput and /dev/input: root in a virtual
// machine. With ELOD also whoever sits there, who comes before the friend.
#include "../src/hands_linux.cpp"
#include <cinttypes>
#include <csignal>
#include <sys/wait.h>
using namespace control;
static int bad = 0;
static void ok(const char *what, bool y, const std::string &more = "") { printf("%s pads: %s  %s\n", y ? "PASS" : "FAIL", what, more.c_str()), fflush(stdout), bad += !y; }
static bool until(const std::function<bool()> &f, int ms = 4000) { for (int64_t e = ms_now() + ms; ms_now() < e; usleep(500)) if (f()) return true; return f(); }

struct Axis { int code, lo, hi, middle; };
struct Kind {
    const char *name;
    int vendor, product, bus;
    std::vector<Axis> axes;
    std::vector<std::pair<int, int>> keys; // this one here is that one for a game
    int lt, rt, rx, ry;                    // of the triggers and of the right stick; -1: the triggers are buttons
};
static const std::vector<std::pair<int, int>> common = {{BTN_SOUTH, BTN_SOUTH}, {BTN_EAST, BTN_EAST}, {BTN_TL, BTN_TL}, {BTN_TR, BTN_TR}, {BTN_SELECT, BTN_SELECT}, {BTN_START, BTN_START}, {BTN_MODE, BTN_MODE}, {BTN_THUMBL, BTN_THUMBL}, {BTN_THUMBR, BTN_THUMBR}};
static std::vector<std::pair<int, int>> with(std::pair<int, int> a, std::pair<int, int> b) { auto v = common; v.push_back(a), v.push_back(b); return v; }
static const std::vector<std::pair<int, int>> same = with({0x133, 0x133}, {0x134, 0x134}), crossed = with({0x133, 0x134}, {0x134, 0x133}); // where the upper two are
static const Kind kinds[] = {
    {"Xbox 360, with a cable", 0x045e, 0x028e, BUS_USB, {{ABS_X, -32768, 32767, 0}, {ABS_Y, -32768, 32767, 0}, {ABS_RX, -32768, 32767, 0}, {ABS_RY, -32768, 32767, 0}, {ABS_Z, 0, 255, 0}, {ABS_RZ, 0, 255, 0}, {ABS_HAT0X, -1, 1, 0}, {ABS_HAT0Y, -1, 1, 0}}, same, ABS_Z, ABS_RZ, ABS_RX, ABS_RY},
    {"Xbox Series, Bluetooth", 0x045e, 0x0b13, BUS_BLUETOOTH, {{ABS_X, 0, 65535, 32768}, {ABS_Y, 0, 65535, 32768}, {ABS_Z, 0, 65535, 32768}, {ABS_RZ, 0, 65535, 32768}, {ABS_BRAKE, 0, 1023, 0}, {ABS_GAS, 0, 1023, 0}, {ABS_HAT0X, -1, 1, 0}, {ABS_HAT0Y, -1, 1, 0}}, same, ABS_BRAKE, ABS_GAS, ABS_Z, ABS_RZ},
    {"DualSense of a PlayStation 5", 0x054c, 0x0ce6, BUS_USB, {{ABS_X, 0, 255, 128}, {ABS_Y, 0, 255, 128}, {ABS_RX, 0, 255, 128}, {ABS_RY, 0, 255, 128}, {ABS_Z, 0, 255, 0}, {ABS_RZ, 0, 255, 0}, {ABS_HAT0X, -1, 1, 0}, {ABS_HAT0Y, -1, 1, 0}}, crossed, ABS_Z, ABS_RZ, ABS_RX, ABS_RY},
    {"DualShock 4 of a PlayStation 4", 0x054c, 0x09cc, BUS_BLUETOOTH, {{ABS_X, 0, 255, 128}, {ABS_Y, 0, 255, 128}, {ABS_RX, 0, 255, 128}, {ABS_RY, 0, 255, 128}, {ABS_Z, 0, 255, 0}, {ABS_RZ, 0, 255, 0}, {ABS_HAT0X, -1, 1, 0}, {ABS_HAT0Y, -1, 1, 0}}, crossed, ABS_Z, ABS_RZ, ABS_RX, ABS_RY},
    {"Pro Controller of a Switch", 0x057e, 0x2009, BUS_BLUETOOTH, {{ABS_X, -32767, 32767, 0}, {ABS_Y, -32767, 32767, 0}, {ABS_RX, -32767, 32767, 0}, {ABS_RY, -32767, 32767, 0}, {ABS_HAT0X, -1, 1, 0}, {ABS_HAT0Y, -1, 1, 0}}, crossed, -1, -1, ABS_RX, ABS_RY},
};
// one in the hand of the person
struct Fake {
    int fd = -1;
    std::atomic<int> strong{-1}, weak{-1}, stops{0};
    std::atomic<bool> stop{false};
    std::thread work;
    std::map<int, ff_effect> plays;
    explicit Fake(const Kind &k)
    {
        fd = ::open("/dev/uinput", O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) return;
        for (int e : {EV_KEY, EV_ABS, EV_FF}) ioctl(fd, UI_SET_EVBIT, e);
        for (auto &b : k.keys) ioctl(fd, UI_SET_KEYBIT, b.first);
        if (k.lt < 0) ioctl(fd, UI_SET_KEYBIT, BTN_TL2), ioctl(fd, UI_SET_KEYBIT, BTN_TR2);
        ioctl(fd, UI_SET_FFBIT, FF_RUMBLE);
        for (auto &a : k.axes) {
            uinput_abs_setup s{};
            s.code = uint16_t(a.code), s.absinfo.minimum = a.lo, s.absinfo.maximum = a.hi, s.absinfo.value = a.middle, ioctl(fd, UI_ABS_SETUP, &s);
        }
        uinput_setup s{};
        s.id.bustype = uint16_t(k.bus), s.id.vendor = uint16_t(k.vendor), s.id.product = uint16_t(k.product), s.ff_effects_max = 8, strncpy(s.name, k.name, sizeof s.name - 1);
        ioctl(fd, UI_DEV_SETUP, &s);
        if (ioctl(fd, UI_DEV_CREATE)) { ::close(fd), fd = -1; return; }
        work = std::thread([this] {
            while (!stop) {
                pollfd p{fd, POLLIN, 0};
                input_event e;
                if (poll(&p, 1, 50) <= 0) continue;
                while (::read(fd, &e, sizeof e) == sizeof e) {
                    if (e.type == EV_UINPUT && e.code == UI_FF_UPLOAD) { uinput_ff_upload u{}; u.request_id = uint32_t(e.value), ioctl(fd, UI_BEGIN_FF_UPLOAD, &u), plays[u.effect.id] = u.effect, u.retval = 0, ioctl(fd, UI_END_FF_UPLOAD, &u); }
                    else if (e.type == EV_UINPUT && e.code == UI_FF_ERASE) { uinput_ff_erase u{}; u.request_id = uint32_t(e.value), ioctl(fd, UI_BEGIN_FF_ERASE, &u), u.retval = 0, ioctl(fd, UI_END_FF_ERASE, &u); }
                    else if (e.type == EV_FF && plays.count(e.code)) { if (e.value) strong = plays[e.code].u.rumble.strong_magnitude, weak = plays[e.code].u.rumble.weak_magnitude; else stops++; }
                }
            }
        });
    }
    ~Fake() { stop = true; if (work.joinable()) work.join(); if (fd >= 0) ioctl(fd, UI_DEV_DESTROY), ::close(fd); }
    void put(int type, int code, int v) { input_event e{}; e.type = uint16_t(type), e.code = uint16_t(code), e.value = v; if (::write(fd, &e, sizeof e) < 0) perror("write"); e.type = EV_SYN, e.code = 0, e.value = 0; if (::write(fd, &e, sizeof e) < 0) perror("write"); }
};
// what a game opens
struct Game {
    int fd = -1;
    std::map<int, int> keys, axes;
    std::string name;
    input_id id{};
    static std::vector<std::string> all()
    {
        std::vector<std::string> r;
        if (DIR *d = opendir("/dev/input")) {
            while (dirent *e = readdir(d)) if (!strncmp(e->d_name, "event", 5)) {
                std::string p = std::string("/dev/input/") + e->d_name;
                char phys[64] = "";
                int f = ::open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                if (f >= 0) { ioctl(f, EVIOCGPHYS(63), phys), ::close(f); if (!strcmp(phys, Mine)) r.push_back(p); }
            }
            closedir(d);
        }
        return r;
    }
    bool open()
    {
        auto l = all();
        if (l.empty() || (fd = ::open(l[0].c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC)) < 0) return false;
        char n[80] = "";
        ioctl(fd, EVIOCGNAME(79), n), ioctl(fd, EVIOCGID, &id), name = n;
        return true;
    }
    void read_()
    {
        input_event e;
        while (::read(fd, &e, sizeof e) == sizeof e) if (e.type == EV_KEY) keys[e.code] = e.value; else if (e.type == EV_ABS) axes[e.code] = e.value;
    }
    bool sees(std::map<int, int> &m, int code, int v, int about = 0) { return until([&] { read_(); return m.count(code) && std::abs(m[code] - v) <= about; }, 1000); }
    ~Game() { if (fd >= 0) ::close(fd); }
};
// A friend who uses the mouse all the time, and somebody at this PC: with the
// small service of owner.c, and with a controller. What the window does is here in short.
static void sits_here(const char *elod)
{
    struct Counts : Hands {
        std::atomic<int> n{0};
        void at(double, double) override { n++; }
        void by(int, int) override { n++; }
        void button(int, bool) override { n++; }
        void wheel(int, int) override { n++; }
        void key(int, bool, bool) override { n++; }
    };
    const std::string place = "/tmp/t_pads." + std::to_string(getpid());
    setenv("ELO_OWNER", place.c_str(), 1);
    auto start = [&] { const pid_t p = fork(); if (!p) execl(elod, elod, "owner", "--sock", place.c_str(), static_cast<char *>(nullptr)), _exit(127); return p; };
    ok("without the small service nobody is noticed", !Owner::possible());
    pid_t service = start();
    ok("and with it somebody may be", until([] { return Owner::possible(); }));
    Puppet p;
    auto h = std::make_shared<Counts>();
    std::atomic<int> alarms{0};
    p.use(h), p.allow(All);
    std::unique_ptr<Owner> owner(Owner::make([&](bool alarm) { alarm ? void(alarms++) : void(p.here()); }));
    std::unique_ptr<PadsIn> own(PadsIn::make([&](int n, const PadState &s) { p.here(n, s); }));
    auto send = [&](std::vector<uint8_t> b) { p.feed(b.data(), b.size(), [](char) {}); };
    auto counts = [&] { const int was = h->n; send({'m', 1, 2, 3, 4}); return h->n > was; };
    ok("it looks at the mouse and the keyboard here", until([&] { return owner->sees(); }) && counts());

    int fd = ::open("/dev/uinput", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    for (int e : {EV_KEY, EV_REL}) ioctl(fd, UI_SET_EVBIT, e);
    for (int k : {int(BTN_LEFT), KEY_Q, KEY_SPACE, KEY_F3, KEY_LEFTCTRL}) ioctl(fd, UI_SET_KEYBIT, k);
    for (int r : {REL_X, REL_Y}) ioctl(fd, UI_SET_RELBIT, r);
    uinput_setup u{};
    u.id.bustype = BUS_USB, u.id.vendor = 0x1d57, strcpy(u.name, "a mouse with keys"), ioctl(fd, UI_DEV_SETUP, &u);
    ok("a mouse and a keyboard", fd >= 0 && !ioctl(fd, UI_DEV_CREATE));
    auto put = [&](int type, int code, int v) { input_event e{}; e.type = uint16_t(type), e.code = uint16_t(code), e.value = v; if (::write(fd, &e, sizeof e) < 0) perror("write"); e.type = EV_SYN, e.code = 0, e.value = 0; if (::write(fd, &e, sizeof e) < 0) perror("write"); };
    usleep(2500000);
    ok("nobody did anything: the friend goes on", !p.waits() && counts());
    int64_t t = ms_now();
    put(EV_REL, REL_X, 30);
    const bool stopped = until([&] { return p.waits() > 0; }, 1000);
    const int64_t took = ms_now() - t;
    ok("the mouse here moves: the friend waits", stopped && took < 60 && !counts(), std::to_string(took) + " ms later");
    usleep(2000000), put(EV_KEY, KEY_Q, 1), put(EV_KEY, KEY_Q, 0), t = ms_now(), usleep(2000000);
    ok("and a key makes it longer", !counts());
    const bool on = until([&] { return !p.waits(); }, 3000);
    ok("three seconds after the last of it the friend goes on", on && ms_now() - t > 2950 && ms_now() - t < 3400 && counts(), std::to_string(ms_now() - t) + " ms");

    auto pad = [&](uint8_t a, uint8_t x) { send({'g', 0, 1, a, 0, 0, 0, x, 0, 0, 0, 0, 0, 0, 0}); };
    pad(0, 0), usleep(2300000), pad(0x10, 0x70), usleep(150000), pad(0, 0), usleep(300000);
    ok("the controller of the friend is not somebody here", !Game::all().empty() && !p.waits());
    {
        Fake mine(kinds[0]);
        until([&] { return false; }, 2300);
        ok("a controller here that nobody holds is nobody", !p.waits() && counts());
        mine.put(EV_ABS, ABS_X, 30000);
        const bool waits = until([&] { return p.waits() > 0; }, 500);
        usleep(3600000);
        const bool still = p.waits() && !counts();
        pad(0x10, 0), usleep(100000);
        Game g;
        ok("its stick is held: the friend waits all that time", waits && still);
        ok("but may play with the own controller", g.open() && ioctl(g.fd, EVIOCGKEY(0), nullptr) >= 0 && [&] { unsigned long k[KEY_CNT / (8 * sizeof(long)) + 1] = {}; ioctl(g.fd, EVIOCGKEY(sizeof k), k); return k[BTN_SOUTH / (8 * sizeof(long))] >> (BTN_SOUTH % (8 * sizeof(long))) & 1; }());
        mine.put(EV_ABS, ABS_X, 0), t = ms_now();
        ok("until it was back for three seconds", until([&] { return !p.waits(); }, 4000) && ms_now() - t > 2950 && ms_now() - t < 3400, std::to_string(ms_now() - t) + " ms");
    }
    put(EV_KEY, KEY_LEFTCTRL, 1), put(EV_KEY, KEY_F3, 1), put(EV_KEY, KEY_F3, 0), put(EV_KEY, KEY_LEFTCTRL, 0);
    ok("Ctrl and F3", until([&] { return alarms == 1; }, 500));
    kill(service, SIGKILL), waitpid(service, nullptr, 0);
    ok("the small service is gone, and that is known", until([&] { return !owner->sees(); }, 1000));
    service = start();
    ok("and called again when it is back", until([&] { return owner->sees(); }, 5000));
    own.reset(), owner.reset(), kill(service, SIGKILL), waitpid(service, nullptr, 0), unlink(place.c_str()), ioctl(fd, UI_DEV_DESTROY), ::close(fd);
}
int main(int argc, char **argv)
{
    ok("this PC can have the controllers of a friend", PadsOut::possible());
    if (bad) return 1;
    std::mutex m;
    std::set<int> seen;
    std::unique_ptr<PadsIn> in;
    std::unique_ptr<PadsOut> out(PadsOut::make([&](int n, uint8_t s, uint8_t w) { std::lock_guard<std::mutex> g(m); if (in) in->shake(n, s, w); }));
    std::unique_ptr<PadsIn> made(PadsIn::make([&](int n, const PadState &p) {
        uint8_t b[13] = {}; // as it goes over the network
        p.write(b), seen.insert(n), out->set(n, PadState::read(b));
    }));
    { std::lock_guard<std::mutex> g(m); in = std::move(made); }
    for (const Kind &k : kinds) {
        printf("--- %s\n", k.name);
        auto hand = std::make_unique<Fake>(k);
        Game g;
        bool here = hand->fd >= 0 && until([&] { return g.open(); });
        ok("a game finds it, as one of an Xbox 360", here && g.id.vendor == 0x045e && g.id.product == 0x028e, g.name);
        if (!here) continue;
        std::string wrong;
        std::vector<double> took;
        for (auto &b : k.keys) for (int on : {1, 0}) {
            timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0), hand->put(EV_KEY, b.first, on);
            if (!g.sees(g.keys, b.second, on)) wrong += " " + std::to_string(b.first);
            clock_gettime(CLOCK_MONOTONIC, &t1), took.push_back(double(t1.tv_sec - t0.tv_sec) * 1e3 + double(t1.tv_nsec - t0.tv_nsec) / 1e6);
        }
        std::sort(took.begin(), took.end());
        char ms[40];
        snprintf(ms, sizeof ms, "half under %.2f ms", took[took.size() / 2]), ok("every button in its place", wrong.empty(), wrong + ms);
        wrong.clear();
        for (auto &a : k.axes) {
            const bool trigger = a.code == k.lt || a.code == k.rt, hat = a.code == ABS_HAT0X || a.code == ABS_HAT0Y;
            const int to = a.code == k.lt ? ABS_Z : a.code == k.rt ? ABS_RZ : a.code == k.rx ? ABS_RX : a.code == k.ry ? ABS_RY : a.code;
            hand->put(EV_ABS, a.code, a.hi);
            if (!g.sees(g.axes, to, hat ? 1 : trigger ? 255 : 32767, 2)) wrong += " high " + std::to_string(a.code) + "=" + std::to_string(g.axes[to]);
            hand->put(EV_ABS, a.code, trigger ? (a.lo + a.hi) / 2 : a.lo);
            if (!g.sees(g.axes, to, hat ? -1 : trigger ? 127 : -32767, 3)) wrong += " low " + std::to_string(a.code) + "=" + std::to_string(g.axes[to]);
            hand->put(EV_ABS, a.code, a.middle);
            if (!g.sees(g.axes, to, 0, 300)) wrong += " middle " + std::to_string(a.code) + "=" + std::to_string(g.axes[to]);
        }
        if (k.lt < 0) for (auto t : {std::pair(BTN_TL2, ABS_Z), std::pair(BTN_TR2, ABS_RZ)}) for (int on : {1, 0}) { hand->put(EV_KEY, t.first, on); if (!g.sees(g.axes, t.second, on * 255)) wrong += " trigger"; }
        ok("the sticks, the triggers and the cross", wrong.empty(), wrong);
        // a game makes it rumble
        ff_effect f{};
        f.type = FF_RUMBLE, f.id = -1, f.u.rumble.strong_magnitude = 0xffff, f.u.rumble.weak_magnitude = 0x8000, f.replay.length = 200;
        bool up = !ioctl(g.fd, EVIOCSFF, &f);
        input_event e{};
        e.type = EV_FF, e.code = uint16_t(f.id), e.value = 1;
        const int64_t t = ms_now();
        up = up && ::write(g.fd, &e, sizeof e) == sizeof e;
        up = up && until([&] { return hand->strong > 0xf000 && hand->weak > 0x7000 && hand->weak < 0x9000; }, 1500);
        ok("the rumble of the game comes to the hand", up, std::to_string(hand->strong) + " " + std::to_string(hand->weak));
        up = until([&] { return hand->stops > 0; }, 1500);
        const int64_t for_ = ms_now() - t;
        ok("and ends when the game wanted it to", up && for_ > 150 && for_ < 450, std::to_string(for_) + " ms of 200");
        hand->put(EV_KEY, BTN_SOUTH, 1), g.sees(g.keys, BTN_SOUTH, 1), hand.reset();
        ok("unplugged: the game loses it too", until([&] { return Game::all().empty(); }, 4000));
    }
    ok("the ones of a friend never go back to the friend", seen.size() == 1 && *seen.begin() == 0);
    // two people at once
    Fake a(kinds[0]), b(kinds[2]);
    ok("two of them", until([] { return Game::all().size() == 2; }));
    { std::lock_guard<std::mutex> g(m); made = std::move(in); }
    made.reset(), out.reset();
    ok("nothing stays plugged in afterwards", until([] { return Game::all().empty(); }, 1000));
    if (argc > 1) sits_here(argv[1]);
    return bad;
}
