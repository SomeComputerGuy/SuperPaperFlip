// The decisions of "Find the best settings" (best_search.h) with made-up devices.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>

#include "best_search.h"
#include "dynres_core.h"
#include "field_rate.h"
#include "last_pictures.h"

using namespace best_settings;

namespace {

const char* const kNames[] = {"Idle", "Running", "Found", "Same", "Lightest", "Processor", "Later", "Failed", "Memory", "Other", "Edge", "Heavier", "Step"};
constexpr int kLightestAlone = 13, kMemoryLine = 14;  // also counted: Lightest without values, any answer with `memory`
int g_bad = 0, g_reached[15] = {};

struct Device : Bench {
    std::function<Load(const Values&)> load;
    std::function<double(int)> slower = [](int) { return 1.0; };  // how much, at the nth measurement
    double display = 1080, own = 720;                             // lines: of the display, and with the player's settings
    int room = -1, line = 64, last = 60;                          // MB; from the measurement after `last` on it is late
    double full = 0;                                              // MB of the pictures at 720 lines
    std::vector<std::pair<Values, Load>> seen;
    double largest = 0, now = 720;
    bool no_room = false, denied = false;

    double lines(const Values& v) const { return v.at(kLines) ? v.at(kLines) : display; }
    double pictures(double lines) const { return full * lines * lines / (720 * 720); }

    Load measure(const Values& v, bool, int, int) override {
        now = lines(v);
        no_room |= now > own * 1.03 && room >= 0 && room < line + pictures(now) - 1e-6;
        largest = std::max(largest, now);
        Load l = load(v);
        const double by = slower((int)seen.size() + 1);
        l.ms *= by, l.gpu *= by;
        seen.push_back({v, l});
        return l;
    }
    Memory memory() override { return {room, line, pictures(now), now}; }
    bool late() override { return denied |= (int)seen.size() > last; }
};

Values values(int lines, int paper = 2, int smaa = 0, int fsr = 0) { return {{kLines, lines}, {"paper_shadows", paper}, {"smaa", smaa}, {kEnlarging, fsr}}; }

World world(int target, double played, double game, double display = 1080) { return {target, display, {true, played, game}}; }

Report search(Device& d, const Values& now, const World& w) {
    d.display = w.display;
    d.own = d.now = d.lines(now);
    const Report r = Search(now, w, d).run();
    g_reached[r.state == State::Lightest && r.values.empty() ? kLightestAlone : (int)r.state]++;
    g_reached[kMemoryLine] += r.memory;
    return r;
}

using Also = std::function<bool(const Report&)>;
void check(const char* what, Device d, const Values& now, const World& w, State want, const Also& also = {}) {
    const Report r = search(d, now, w);
    if (r.state == want && (!also || also(r))) return;
    g_bad++;
    printf("WRONG %s: %s%s, %zu measured, up to %.0f lines:", what, kNames[(int)r.state], r.memory ? " (memory)" : "", d.seen.size(), d.largest);
    for (const auto& [name, value] : r.values) printf(" %s=%d", name.c_str(), value);
    puts("");
}

Device device(std::function<Load(const Values&)> load) {
    Device d;
    d.load = std::move(load);
    return d;
}

double size(const Values& v, double display = 1080) { return (v.at(kLines) ? v.at(kLines) : display) / 720; }
bool none(const Report& r) { return r.values.empty(); }
bool nothing_lower(const Report& r) { return !r.values.contains(kLines) && !r.values.contains("paper_shadows"); }
Also lines(int want) {
    return [=](const Report& r) { return r.values.contains(kLines) && r.values.at(kLines) == want; };
}

void known_cases() {
    const auto heavy = [](double at1080) { return device([=](const Values& v) { const double g = at1080 * size(v) * size(v) / 2.25; return Load{g, g}; }); };
    const auto flat = [](double ms) { return device([=](const Values&) { return Load{ms, ms}; }); };
    const auto line = [](double ms, double gpu = 1) { return device([=](const Values& v) { return Load{ms * size(v), gpu * size(v)}; }); };

    World changed = world(60, 30, 5);
    changed.played.current = false;
    check("settings changed in the menu", line(4), values(720), changed, State::Later);

    const auto between = [](double fixed, double sized, double played = 60) {
        World w = world(60, played, 5);
        w.between = true, w.played.between_fixed = fixed, w.played.between_sized = sized;
        return w;
    };
    check("pictures in between, their cost not known yet", heavy(4), values(720), between(0, 0), State::Later);
    check("4 of 16.7 at 1080, light pictures in between: 1080", heavy(4), values(720), between(2, 1), State::Found, lines(1080));
    check("the same, pictures in between 14.7 at 1080: 720 kept", heavy(4), values(720), between(2, 2.5), State::Found, [](const Report& r) { return !r.values.contains(kLines); });
    check("pictures in between make it miss: lower", heavy(8), values(1080), between(2, 2.5, 34), State::Found, lines(720));

    // a graphics chip of 29 ms at 1080 lines, a drawing thread of 20 ms
    const Device slow = device([](const Values& v) { const double r = size(v), g = r >= 1.5 ? 29 : r >= 1 ? 15 : 5; return Load{std::max(20.0, g), g}; });
    check("chip 29, processor 20, 34 played: lower", slow, values(1080), world(60, 34, 20), State::Lightest, lines(720));
    check("the same at 720, game thread 18.9", slow, values(720), world(60, 40, 18.9), State::Processor, none);
    check("only the drawing thread 20, 1080", slow, values(1080), world(60, 34, 8), State::Lightest, lines(720));
    check("only the drawing thread 20, 720: nothing", slow, values(720), world(60, 40, 8), State::Lightest, none);
    check("15.2 of 16.7, held", heavy(15.2), values(1080), world(60, 59.9, 9), State::Edge);
    check("20.5 of 33, held", heavy(20.5), values(1080), world(30, 30, 16), State::Found, nothing_lower);
    check("32.8 of 33, 28.5 played", heavy(32.8), values(1080), world(30, 28.5, 16), State::Found, lines(720));

    Device small = line(3);
    small.room = 180, small.full = 80;
    check("180 MB free, 80 MB of pictures at 720: 1080 not made", small, values(720), world(30, 30, 9), State::Found, [](const Report& r) { return r.memory && !r.values.contains(kLines); });
    small.room = 208, small.full = 60;
    check("208 MB free, 60 MB of pictures: 1080", small, values(720), world(30, 30, 9), State::Found, [](const Report& r) { return lines(1080)(r) && !r.memory; });

    check("parts missing with the present ones", device([](const Values& v) { return Load{3, 3, v.at("paper_shadows") != 2}; }), values(720), world(30, 30, 9), State::Failed);
    check("one effect held back: left out", device([](const Values& v) { return Load{3, 3, !v.at("smaa")}; }), values(720), world(30, 30, 9), State::Found, [](const Report& r) { return !r.values.contains("smaa") && r.values.contains(kLines); });
    check("only what could be better held back", device([](const Values& v) { return Load{3, 3, !v.at("smaa")}; }), values(1080), world(30, 30, 9), State::Failed);

    for (const double ms : {36.6, 45.0, 60.0}) check("too heavy for 30, 30 played: the slow moment only began", heavy(ms), values(1080), world(30, 30, 16), State::Heavier, none);
    check("45 ms with any settings, 30 played: nothing added", flat(45), values(1080), world(30, 30, 16), State::Heavier, none);
    check("calm picture 20.5, 25 played before it: nothing", heavy(20.5), values(1080), world(30, 25, 16), State::Other, none);
    check("39 played, 4.6 of 16.7", line(4.6), values(720), world(60, 39, 9), State::Other, none);

    const Device drawing = device([](const Values& v) { return Load{18 + 4.3 * v.at("paper_shadows") + 3 * v.at("smaa"), 6 * size(v)}; });
    for (const int from : {1, 5})
        for (const double by : {1.0, 1.03, 1.1}) {
            Device d = drawing;
            d.slower = [=](int n) { return n > from ? by : 1; };
            check("drawing thread 18 to 29.6, slower later on: 1080 kept", d, values(1080, 2, 1), world(30, 28, 16), State::Found, [](const Report& r) { return !r.values.contains(kLines); });
        }
    Device warm = device([](const Values& v) { return Load{26 + 2.0 * v.at("paper_shadows"), 0}; });
    warm.slower = [](int n) { return n > 2 ? 1.2 : 1; };
    check("the lightest missed too when the device is warm", warm, values(1080), world(30, 28, 16), State::Step, [](const Report& r) { return r.values.at("paper_shadows") == 0; });

    for (const double game : {14.9, 15.1, 15.8, 16.6}) check("chip 29 / 12.9, 34 played, game thread fits", heavy(29), values(1080), world(60, 34, game), State::Found, lines(720));
    check("60 at 2160, game thread 30.5, 16 played", heavy(15), values(2160), world(30, 16, 30.5, 2160), State::Found, lines(1440));
    check("chip 29, game thread 20: out of reach", heavy(29), values(1080), world(60, 34, 20), State::Lightest, lines(720));
    for (const double fps : {28.4, 28.0, 27.0, 25.0}) check("16 of 33 ms, missed", line(16), values(720), world(30, fps, 16), State::Other, none);
    for (const double fps : {56.9, 56.0, 54.0, 50.0}) check("4.6 of 16.7 ms, missed", line(4.6), values(720), world(60, fps, 9), State::Other, none);
    check("12 of 16.7 ms, 46 played", line(12), values(720), world(60, 46, 9), State::Other, none);

    check("game thread 20, chip 4.6", line(4.6), values(720), world(60, 48, 20), State::Processor, none);
    check("42 of 120 played, graphics 4.2 of 8.3", flat(4.2), values(720), world(120, 42, 1.5), State::Other, none);
    check("28 of 30 played, 27 with any settings", flat(27), values(1080), world(30, 28, 7), State::Other, none);
    check("nothing holds, nothing is faster", flat(40), values(1080), world(30, 20, 9), State::Lightest, none);
    check("nothing holds, chip 60 at 1080", device([](const Values& v) { return Load{40 + 9 * size(v), 40 + 9 * size(v)}; }), values(1080), world(30, 18, 9), State::Lightest, lines(480));
    check("120 holds, more is offered", device([](const Values& v) { return Load{2.0 * size(v) + v.at("smaa"), 1}; }), values(720), world(120, 119.8, 4), State::Found, lines(1080));
    check("shadows that the player switched off stay off, held", line(1), values(720, 0), world(60, 60, 4), State::Found, [](const Report& r) { return !r.values.contains("paper_shadows") && r.values.contains("smaa"); });
    check("the same, missed", heavy(29), values(1080, 0), world(60, 34, 9), State::Found, [](const Report& r) { return !r.values.contains("paper_shadows"); });
    check("the picture fills the display: nothing to enlarge", line(1), values(720), world(60, 60, 4), State::Found, [](const Report& r) { return lines(1080)(r) && !r.values.contains(kEnlarging); });
    check("the picture stays smaller: enlarged sharply", device([](const Values& v) { return Load{size(v) > 1.2 ? 20.0 : 3.0, 1}; }), values(720), world(60, 60, 4), State::Found, [](const Report& r) { return r.values.contains(kEnlarging) && !r.values.contains(kLines); });
    check("a display smaller than 480 lines", line(1), values(0), world(60, 40, 4, 360), State::Other, none);
    check("a slow one smaller than 480 lines gets no larger picture", flat(30), values(0), world(60, 30, 4, 360), State::Lightest, none);

    for (const double ms : {33.2, 33.4, 33.73, 33.8, 34.0}) check("just holds: 29.6 played", flat(ms), values(1080), world(30, 29.6, 16), State::Edge);
    check("the heavy scene has just begun: 35 ms, 29.6 played", heavy(35), values(1080), world(30, 29.6, 16), State::Heavier, none);
    for (const double fps : {29.6, 29.3}) check("chip 28.68 of 33.3, hardly missed", heavy(28.68), values(1080), world(30, fps, 16), State::Edge, none);
    check("the same, 28.4 played: one step", heavy(28.68), values(1080), world(30, 28.4, 16), State::Found, lines(720));
    check("edge at 1440, 15.8 of 16.7: one step, never further", heavy(8.9), values(1440), world(60, 58, 9, 1440), State::Found, lines(1080));
    check("edge, a step lower does not help: kept", flat(32), values(1080), world(30, 29, 9), State::Edge, none);
    check("10.9 of 16.7, 58.9 played", line(10.9 / 1.5), values(1080), world(60, 58.9, 9), State::Found, nothing_lower);
    check("the same, 58.7 played", line(10.9 / 1.5), values(1080), world(60, 58.7, 9), State::Other, none);

    const Device battle = device([](const Values& v) { const double g = 32.8 * (0.3 + 0.7 * size(v) * size(v) / 2.25); return Load{g, g}; });
    for (const double fps : {28.4, 27.0, 24.1}) check("1440, 50.7 ms: one step", battle, values(1440), world(30, fps, 16, 1440), State::Step, lines(1080));
    check("the same, 23.9 played: 720", battle, values(1440), world(30, 23.9, 16, 1440), State::Found, lines(720));
}

void last_pictures() {
    const auto pictures = [](std::vector<std::pair<int, double>> parts) {
        LastPictures p;
        for (const auto& [n, ms] : parts)
            for (int i = 0; i < n; i++) p.add(ms, 5);
        return p;
    };
    const auto expect = [](const char* what, bool ok) {
        if (!ok) printf("WRONG last pictures: %s\n", what), g_bad++;
    };
    LastPictures p = pictures({{300, 33.33}, {31, 40}});
    expect("calm for ten seconds, a heavy second: missed", p.enough() && p.steady() < 29.4 && std::abs(p.game() - 5) < 1e-9);
    expect("heavy until half a second ago: missed", pictures({{100, 40}, {16, 33.33}}).steady() < 29.4);
    expect("heavy until a second ago: held", pictures({{100, 40}, {31, 33.33}}).steady() >= 29.4);
    expect("one slow one as the menu opens: held", pictures({{60, 16.67}, {1, 70}}).steady() >= 58.8);
    expect("too few", !pictures({{8, 33.33}}).enough());
    p.clear();
    expect("cleared", !p.enough());
}

struct Random {
    uint32_t seed = 1;
    double operator()(double from, double to) {
        seed = seed * 1664525 + 1013904223;
        return from + (to - from) * (seed >> 8) / 16777216.0;
    }
    bool one_in(int n) { return (*this)(0, n) < 1; }
};

// Any device and any play before it: rules that every answer keeps
void any_device(int number, Random& random) {
    constexpr int kTargets[] = {30, 60, 120}, kChoices[] = {0, 480, 720, 1080, 1440, 2160};
    constexpr double kDisplays[] = {480, 720, 1000, 1080, 1440, 2160}, kRound = 1e-6;
    const double k = random(0.2, 3), base = k * random(0.2, 12), points = k * random(0, 12), paper = random(0, 3), smaa = random(0, 3), fsr = random(0, 1), processor = random(0, 40), chip_base = random(0, 20), chip_points = random(0, 10);
    const double display = kDisplays[(int)random(0, 6)];
    const bool clock = !random.one_in(5);
    const int hole = random.one_in(6) ? (int)random(0, 4) : -1;  // what has parts missing
    const auto pure = [=](const Values& v) {
        const double s = size(v, display), r = s * s, chip = chip_base + chip_points * r;
        const bool missing = (hole == 0 && s > 1.2) || (hole == 1 && v.at("smaa")) || (hole == 2 && !v.at("paper_shadows")) || (hole == 3 && s < 0.8);
        return Load{std::max({processor, chip, base + points * r + paper * r * v.at("paper_shadows") + smaa * r * v.at("smaa") + fsr * v.at(kEnlarging)}), clock ? chip : 0, !missing};
    };
    Device d = device(pure);
    if (random.one_in(10)) d.last = (int)random(1, 12);
    d.room = random.one_in(2) ? -1 : (int)random(0, 800), d.line = random.one_in(2) ? 64 : 384, d.full = random(5, 200);
    const double grows = random(0, 0.3);
    const int growing = (int)random(0, 5), from = (int)random(1, 9);
    if (growing == 1) d.slower = [=](int n) { return n > from ? 1 + grows : 1; };
    if (growing == 2) d.slower = [=](int n) { return 1 + grows * std::min(n - 1, 10) / 10; };
    if (growing == 3) d.slower = [=](int n) { return 1 + grows / 10 * (n * 7919 % 13) / 13; };
    const bool steady_load = growing == 0 || growing == 4;

    const Values now = values(kChoices[(int)random(0, 6)], (int)random(0, 3), (int)random(0, 2), (int)random(0, 2));
    World w = world(kTargets[(int)random(0, 3)], 0, 0, display);
    const double field = 1000.0 / w.target;
    w.played.steady = w.target * (random.one_in(2) ? random(0.98, 1.0) : random.one_in(2) ? random(0.9, 0.98) : random(0.3, 0.98));
    w.played.game = random.one_in(8) ? 0 : random(0, 1.6) * field;
    const double rate = w.played.steady / w.target, game = w.played.game;
    const bool held = rate >= 0.98, missed = rate < 0.95, near = rate >= 0.8;

    const Report r = search(d, now, w);
    const auto after = [&](const Report& report) {
        Values v = now;
        for (const auto& [name, value] : report.values) v[name] = value;
        return v;
    };
    const Values then = after(r);
    const auto lines_of = [&](const Values& v) { return d.lines(v); };
    const double lines_now = lines_of(now);
    double step = std::min(lines_now, 480.0);  // the next lower resolution
    for (const int h : kHeights)
        if (h * 1.3 < lines_now) step = h;
    const double lowest_lines = near ? step : std::min(lines_now, 480.0);
    const auto is_lightest = [&](const Values& v) { return lines_of(v) <= lowest_lines * 1.021 && !v.at("paper_shadows") && !v.at("smaa") && !v.at(kEnlarging); };

    const char* broken = nullptr;
    const auto must = [&](bool ok, const char* rule) {
        if (!ok && !broken) broken = rule;
    };
    const Load& first = d.seen.at(0).second;
    const double today = first.ms, chip = first.gpu > 0 ? first.gpu : today;
    double light = 0;
    bool holes = d.denied, light_seen = false;
    for (const auto& [v, l] : d.seen) {
        holes |= !l.whole;
        if (is_lightest(v) && l.whole) light = l.ms, light_seen = true;
    }
    bool heavier = lines_of(then) > lines_now * 1.001, lighter = lines_of(then) < lines_now * 0.999;
    for (const Look& l : kLooks) heavier |= then.at(l.option) > now.at(l.option), lighter |= then.at(l.option) < now.at(l.option);
    const bool empty = r.values.empty(), found = r.state == State::Found, step_down = r.state == State::Step, out_of_reach = r.state == State::Lightest;

    must(d.seen.size() <= 50, "ends soon");
    must(!d.no_room, "no picture larger than the memory");
    must(held || !heavier, "missed: nothing heavier");
    must(!held || !lighter, "held: nothing lighter");
    must(!(heavier && lighter), "one way only");
    must(!near || !lighter || lines_of(then) >= step - 1e-9, "near the lines: one step lower at most");
    must(then.at("paper_shadows") <= now.at("paper_shadows"), "never more paper shadows");
    must(missed || (r.state != State::Processor && !out_of_reach), "held or at the edge: never out of reach");
    must(found || out_of_reach || step_down || empty, "values only with an offer");
    must(!r.memory || (held && (found || r.state == State::Same || r.state == State::Failed)), "memory only upwards");
    if (r.state == State::Processor) must(game > field && chip <= game && light_seen, "processor");
    if (r.state == State::Other) must(!held && (missed ? game <= field && today <= 0.9 * field + kRound : today <= 0.8 * field + kRound), "other: the picture is fast enough");
    must(r.state != State::Later, "later: only without a second of play");
    if (r.state == State::Heavier) must(!missed && (today > field / 0.98 - kRound || !steady_load) && (held ? d.seen.size() == 1 : light_seen), "heavier: the picture is slower than play");
    if (r.state == State::Edge) must(!missed && ((today > 0.8 * field && today <= field / 0.98 + kRound) || !steady_load) && (held || light_seen || today <= 0.9 * field + kRound), "edge: at the limit");
    if (r.state == State::Same) must(held && today <= 0.8 * field + kRound && !holes, "same: holds and all measured");
    if (r.state == State::Failed) must(holes, "failed: something was not measured");
    if (found) {
        const auto& [last, load] = d.seen.back();
        must(!empty && last == then && load.whole && load.ms <= 0.9 * field + kRound && (!heavier || today <= 0.8 * field + kRound) && (held || game <= field), "found: measured, holds");
    }
    if (out_of_reach && !empty) must(game > field || lowest_lines <= 480 * 1.021 || lines_now <= 480 * 1.021, "out of reach: the lowest was tried");
    if (step_down) must(!empty && missed && near && game <= field, "a step: more was possible");
    if (out_of_reach || step_down) {
        must(light_seen && (game > field || light > 0.9 * field), "out of reach: the lightest measured");
        const double hardly = std::max(game, light * 1.05);
        if (steady_load && empty) must(today <= hardly + kRound, "out of reach: nothing is faster");
        if (steady_load && !empty) must(pure(then).ms <= hardly + kRound && today > hardly - kRound, "out of reach: the graphics are no longer the slower part");
    }
    if (steady_load && !holes && (found || r.state == State::Same || ((out_of_reach || step_down) && !empty)))
        for (const Look& l : kLooks)
            for (const int more : l.steps) {
                if (more <= then.at(l.option) || (more > now.at(l.option) && (!held || l.taste))) continue;
                if (l.option == std::string(kEnlarging) && !now.at(kEnlarging) && lines_of(then) * 1.02 >= display) continue;
                Values better = then;
                better[l.option] = more;
                const double limit = out_of_reach || step_down ? std::max(game, light * 1.05) : !missed || light > 0.8 * field ? 0.9 * field : 0.8 * field;
                must(pure(better).ms > limit - kRound, "nothing better was left out");
            }

    // The same place with one or two late pictures more: never more against less, and never more than a step apart
    if (steady_load && d.last == 60) {
        constexpr int kMostLate = 13;
        const double refresh = 1000.0 / (random.one_in(2) ? 60 : 120);
        int part[kMostLate];
        Values got[kMostLate];
        bool whole = true;
        for (int late = 0; late < kMostLate; late++) {
            LastPictures p;
            for (int i = 0; i < 2 * w.target; i++) p.add(field + (i >= 2 * w.target - late ? refresh : 0), 5);
            w.played.steady = p.steady();
            Device again = device(pure);
            again.display = display, again.own = again.now = lines_now, again.room = d.room, again.line = d.line, again.full = d.full;
            const Report a = Search(now, w, again).run();
            got[late] = after(a);
            whole &= a.state != State::Failed;
            const double x = w.played.steady / w.target;
            part[late] = x >= 0.98 ? 0 : x >= 0.95 ? 1 : 2;
        }
        const auto way = [&](const Values& v) {
            bool up = lines_of(v) > lines_now * 1.001, down = lines_of(v) < lines_now * 0.999;
            for (const Look& l : kLooks) up |= v.at(l.option) > now.at(l.option), down |= v.at(l.option) < now.at(l.option);
            return up ? 1 : down ? -1 : 0;
        };
        for (int late = 0; whole && late < kMostLate; late++)
            for (int more = late + 1; more <= late + 2 && more < kMostLate; more++) {
                if (part[late] == part[more]) continue;
                const int a = way(got[late]), b = way(got[more]);
                must(a * b >= 0, "late pictures: more against less");
                must(b <= a, "late pictures: more of them, never heavier");
                must(lines_of(got[more]) >= step - 1e-9 && lines_of(got[late]) >= step - 1e-9, "late pictures: never more than a step apart");
            }
    }

    if (!broken || ++g_bad > 12) return;
    printf("WRONG device %d, %s: %s; wanted %d, today %.2f chip %.2f game %.2f lightest %.2f of %.2f, played %.3f, display %.0f, growing %d, measured %zu:", number, broken, kNames[(int)r.state], w.target, today, chip, game, light, field, rate, display, growing, d.seen.size());
    for (const auto& [name, value] : now) printf(" %s %d>%d", name.c_str(), value, then.at(name));
    puts("");
}

// the game's speed on a display (field_rate.h)
void displays() {
    constexpr double kConsole = 60 * 1000 / 1001.0;
    const auto speed = [](const char* what, double shown, double want) {
        const double got = field_rate(kConsole, shown);
        const bool ok = std::abs(got - want) < 0.0001;
        printf("%s: %.4f fields a second: %s\n", what, got, ok ? "ok" : "WRONG");
        g_bad += !ok;
    };
    speed("a display of 60", 60, 59.988);
    speed("a display of 120", 120, 59.988);
    speed("a television of 59.94", 59.94, 59.928);
    speed("a display of 59.95", 59.95, 59.938);
    speed("a display of 144", 144, kConsole);
    speed("a display of 90", 90, kConsole);
    speed("a display of 50", 50, kConsole);
    speed("a display of 30", 30, kConsole);
    speed("an unknown display", 0, kConsole);
}

// What dynamic resolution goes by: the work of two threads, one of which tells it a few pictures later.
void busy_chip() {
    dynres::BusyUnion busy;
    double sum = 0;
    for (int i = 0; i < 300; i++) {
        const double at = 1e9 + i * 16e6;
        busy.add(at, at + 10e6);
        if (i >= 6) busy.add(at - 6 * 16e6 + 8e6, at - 6 * 16e6 + 13e6);  // 2 of its 5 ms beside the other's
        if (i % 30 == 29) sum += busy.take();
    }
    const double pictures = 300 - dynres::BusyUnion::kLate / 16e6;
    const double got = sum / 1e6 / pictures;
    const bool ok = std::abs(got - 13) < 0.2;
    printf("the chip's work of two threads: %.2f ms a picture: %s\n", got, ok ? "ok" : "WRONG");
    g_bad += !ok;
}

}  // namespace

int main() {
    known_cases();
    last_pictures();
    displays();
    busy_chip();
    Random random;
    for (int i = 0; i < 200000; i++) any_device(i, random);
    printf("answers:");
    for (int i = (int)State::Found; i <= kMemoryLine; i++) {
        if (i == (int)State::Memory) continue;  // comes before the search
        printf(" %s %d", i == kLightestAlone ? "Lightest without values" : i == kMemoryLine ? "with too little memory" : kNames[i], g_reached[i]);
        g_bad += !g_reached[i];
    }
    printf("\n%d wrong\n", g_bad);
    return g_bad != 0;
}
