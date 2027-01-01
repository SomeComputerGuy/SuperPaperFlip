// SPDX-License-Identifier: MPL-2.0
// Recorded input, the player's controls, and the reports of the Remote that the game reads.
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

#include "input/controls.h"
#include "input/recording.h"
#include "runtime.h"
#include "system/clock.h"
#include "system/machine.h"
#include "system/remote.h"
#include "system_test.h"

namespace {

constexpr uint64_t kSecond = 60'750'000, kStep = kSecond / 60;
constexpr uint32_t kReport = 0x80100000;

void recordings() {
    using namespace input;
    Recording r;
    std::string err;
    check(r.read("# a run\n1000 right\n+500 right 2 # jumps\n2s right\n+100ms shake at -0.5 0.25 stick 0.75 -0.5 feels 0 -0.8 0.6\n", err), "recorded input is read " + err);
    bool good = r.at(999) == Remote{} && r.at(1000).buttons == kRight && r.at(2000).buttons == (kRight | kTwo) && r.at(3 * kSecond).shake;
    const Remote last = r.at(4 * kSecond);
    good &= last.shake && last.pointing && last.x == -0.5f && last.y == 0.25f && last.acceleration[2] == 0.6f && last.stick_x == 0.75f && last.stick_y == -0.5f && !last.buttons;
    check(good, "recorded input comes at its time");
    check(r.read("10 2\n20\n30 a\n40\n", err) && !r.at(5).buttons && r.at(25).buttons == kTwo && !r.at(28).buttons && r.at(35).buttons == kA && !r.at(50).buttons,
          "a press between two steps is not lost");
    bool refused = true;
    for (const char* bad : {"x 2", "10 jump", "10 at 1", "20 2\n10 1", "-5 2"}) refused &= !r.read(bad, err);
    check(refused, "damaged recordings are refused");

    // what was given is written down and comes again, bit for bit
    std::vector<Remote> given;
    FILE* file = tmpfile();
    Recorder recorder(file);
    for (uint32_t i = 0, x = 1; i < 5000; i++) {
        x = x * 1664525 + 1013904223;
        Remote m = given.empty() ? Remote{} : given.back();
        if (x >> 28 == 0) m.buttons = x >> 8 & kButtons & ~0xE0;
        if (x >> 28 == 1) m.shake = !m.shake, m.pointing = x & 0x100, m.x = m.pointing ? std::sin((float)i) : 0, m.y = m.pointing ? std::cos((float)i) : 0;
        if (x >> 28 == 3) m.stick_x = std::cos((float)i), m.stick_y = std::sin((float)i);
        if (x >> 28 == 2) m.acceleration[1] = -std::cos((float)i), m.acceleration[2] = std::sin((float)i);
        given.push_back(m), recorder.add(i * kStep, m);
    }
    std::string text((size_t)ftell(file), 0);
    rewind(file);
    good = fread(text.data(), 1, text.size(), file) == text.size() && r.read(text, err);
    fclose(file);
    for (uint32_t i = 0; good && i < given.size(); i++) good = r.at(i * kStep) == given[i];
    check(good, "written input reads the same");
}

void controls() {
    using namespace input;
    Controls c;
    uint64_t time = kSecond;
    const auto step = [&] { return c.read(time += kStep); };
    check(step() == Remote{}, "nothing is held at first");
    Pad pad;
    pad.buttons = kEast, c.pad(pad), pad.buttons = 0, c.pad(pad);
    check(step().buttons == kTwo && !step().buttons, "a press that is shorter than a step counts once");
    const auto held = [&](uint32_t buttons) { pad.buttons = buttons, c.pad(pad); const Remote r = step(); pad.buttons = 0, c.pad(pad), step(); return r; };
    check(held(kEast).buttons == kTwo && held(kSouth).buttons == kOne, "the right button is \"yes\", the lower one \"no\"");
    check(held(kSouth | kEast).buttons == (kOne | kTwo) && held(kWest).buttons == (kOne | kTwo), "a Pixl is held while jumping, the quick menu has its button");
    check(held(kNorth).buttons == kA && held(kShoulderRight).buttons == kA, "the upper button turns, and the right shoulder too");
    check(held(kShoulderRight).buttons == kA && held(kTriggerRight).shake && held(kTriggerLeft).shake, "the shoulders turn and shake");
    pad.lx = 1, pad.ly = -0.3f, c.pad(pad);
    const Remote east = step();
    check(east.buttons == kRight && east.stick_x == 1 && east.stick_y == -0.3f, "the left stick walks");
    pad.ly = -1, c.pad(pad);
    check(step().buttons == (kRight | kUp), "the left stick walks in two directions");
    c.keys(kLeft, false);
    check(step().buttons == kUp, "left and right together are nothing");
    c.keys(0, false), pad = {}, c.pad(pad);
    c.keys(0, true), c.keys(0, false);
    check(step().shake && !step().shake, "a short shake counts once");
    pad.rx = 1, c.pad(pad);
    for (int i = 0; i < 15; i++) step();
    Remote r = step();
    check(r.pointing && r.x > 0.4f && r.x < 0.7f && r.y == 0, "the right stick moves the pointer");
    pad.rx = 0, c.pad(pad);
    const float there = step().x;
    pad.buttons = kEast, c.pad(pad);
    for (int i = 0; i < 59; i++) r = step();
    check(r.pointing && r.x == there && r.y == 0 && r.buttons == kTwo, "the pointer stays where it is while the thumb goes to a button");
    pad.buttons = 0, c.pad(pad);
    for (int i = 0; i < 60; i++) r = step();
    check(!r.pointing, "the pointer is gone when nobody uses it");
    pad.rx = 1, c.pad(pad), step(), pad.rx = 0, pad.lx = 1, c.pad(pad);
    check(!step().pointing, "walking on ends pointing");
    pad = {}, c.pad(pad);
    const auto press_left = [&] { pad.buttons = kShoulderLeft, c.pad(pad), pad.buttons = 0, c.pad(pad); };
    press_left(), pad.rx = 1, c.pad(pad), step(), pad.rx = 0, c.pad(pad), press_left();
    check(!step().pointing, "the button turns the pointer off at once, after the stick, too");
    pad = {}, pad.one_stick = true, press_left(), pad.buttons = kPadRight, c.pad(pad);
    for (int i = 0; i < 15; i++) r = step();
    check(r.pointing && r.x > 0.4f && !(r.buttons & kRight), "without a right stick the directions move the pointer");
    pad.buttons = 0, press_left(), pad.buttons = kPadRight, c.pad(pad), r = step();
    check(!r.pointing && r.buttons == kRight, "and the player again when it is off");
    pad = {}, c.pad(pad), c.keys(0, false, true), c.keys(kUp, false, true), step(), r = step();
    check(r.pointing && !r.buttons, "a key does the same");
    c.keys(0, false), c.keys(0, false, true), c.keys(0, false);
    check(!step().pointing, "and turns it off");
    pad.rx = 1, c.pad(pad), step(), pad.rx = 0, c.pad(pad), press_left();
    check(!step().pointing, "one press takes away the pointer that the stick brought");
    c.touch(true, 0.25f, -0.5f), c.touch(false, 0, 0);
    r = step();
    check(r.pointing && r.x == 0.25f && r.y == -0.5f && !step().pointing, "a touch points once");

    // a controller with sensors, held level, then turned like a wheel: its right side goes down by 30 degrees
    const float still[3] = {}, up[3] = {0, 1, 0};
    for (int i = 0; i < 250; i++) c.motion(still, up, 0.004f);
    r = step();
    check(std::fabs(r.acceleration[1] + 1) < 0.01f && std::fabs(r.acceleration[2]) < 0.01f && !r.shake, "a level controller is a level Remote");
    const float turning[3] = {0, 0, -30};
    for (int i = 1; i <= 250; i++) {
        const float angle = (float)i / 250 * 30 / 57.29578f, felt[3] = {-std::sin(angle), std::cos(angle), 0};
        c.motion(turning, felt, 0.004f);
    }
    r = step();
    check(r.acceleration[2] > 0.4f && r.acceleration[2] < 0.6f && !r.shake, "a tilted controller tilts the Remote " + std::to_string(r.acceleration[2]));
    for (int i = 0; i < 10; i++) {
        const float push[3] = {0, i < 5 ? 4.0f : -2.0f, 0};
        c.motion(still, push, 0.004f);
    }
    check(step().shake, "a shaken controller shakes the Remote");
    for (int i = 0; i < 20; i++) c.motion(still, i < 5 ? std::array{0.0f, 4.0f, 0.0f}.data() : up, 0.004f);
    c.forget_movement();
    check(!step().shake, "but not if it happened while the game stood still");
    c.no_motion();
    // the pointer follows the controller: to the left and up
    pad.buttons = kShoulderLeft, c.pad(pad), pad.buttons = 0, c.pad(pad), step();
    for (int i = 0; i < 250; i++) c.motion(still, up, 0.004f);
    const float x = step().x, y = step().y, left_up[3] = {40, 40, 0};
    for (int i = 0; i < 25; i++) c.motion(left_up, up, 0.004f);
    r = step();
    check(r.pointing && r.x < x - 0.1f && r.y < y - 0.1f, "turning the controller moves the pointer " + std::to_string(r.x - x) + " " + std::to_string(r.y - y));
    c.no_motion();
    // a gyroscope that says 1 degree a second at rest, with the noise of a real one, and then a slow turn by hand
    const float before = step().x;
    auto noise = [n = 1u]() mutable { return n = n * 1103515245 + 12345, ((n >> 16 & 1023) / 511.5f - 1) * 0.1f; };
    for (int i = 0; i < 240 * 60; i++) {
        const float drifts[3] = {noise(), 1 + noise(), noise()}, rests[3] = {noise() / 50, 1 + noise() / 50, noise() / 50};
        c.motion(drifts, rests, 1 / 240.0f);
    }
    const float rested = step().x;
    check(std::fabs(rested - before) < 0.25f, "a controller at rest leaves the pointer where it is " + std::to_string(rested - before));
    for (int i = 0; i < 240 * 3; i++) {
        const float angle = (float)i / 240 * 5 / 57.29578f, slow[3] = {5 * std::sin(angle * 9) + noise(), 6 + noise(), noise()}, held[3] = {noise() / 50, std::cos(angle / 9), std::sin(angle / 9)};
        c.motion(slow, held, 1 / 240.0f);
    }
    const float turned = step().x;
    check(std::fabs(turned - rested) > 0.4f, "a slow turn is not taken for one " + std::to_string(turned - rested));
    c.no_motion(), press_left(), step();

    // a phone without a gyroscope: held level, tipped by 45 degrees in 0.3 s, shaken
    for (int i = 0; i < 250; i++) c.motion(nullptr, up, 0.004f);
    bool calm = !step().shake;
    for (int i = 1; i <= 250; i++) {
        const float angle = (float)std::min(i, 75) / 75 * 45 / 57.29578f, felt[3] = {0, std::cos(angle), std::sin(angle)};
        c.motion(nullptr, felt, 0.004f);
        if (i % 4 == 0) calm &= !step().shake;
    }
    check(calm, "tipping it is no shake");
    for (int i = 0; i < 50; i++) {
        const float push = i / 10 % 2 ? -2.0f : 2.0f, felt[3] = {push, 0.7f, 0.7f};
        c.motion(nullptr, felt, 0.004f);
    }
    check(step().shake, "a phone without a gyroscope shakes the Remote");
    for (int i = 0; i < 250; i++) c.motion(nullptr, up, 0.004f);
    step();
    check(!step().shake, "and stops");
    pad = {}, pad.one_stick = true, press_left(), pad.buttons = kPadRight, c.pad(pad), step();
    r = step();
    check(r.pointing && !(r.buttons & kRight), "the directions move the pointer, since it can't");
}

input::Remote g_held;

void reports() {
    using namespace console;
    Cpu c = new_console((uint32_t)kStep);
    remote_start();
    g_player = [](uint64_t) { return g_held; };
    const auto call = [&](const char* name, uint32_t a, uint32_t b, uint32_t d) {
        c.r[3] = a, c.r[4] = b, c.r[5] = d;
        for (const RemoteFunction& f : kRemoteFunctions) if (name == std::string(f.name)) return f.run(&c), c.r[3];
        return ~0u;
    };
    const auto step = [&] { skip_to_next(&c), run_events(&c); return call("KPADRead", 0, kReport, 16); };
    c.f[1].ps0 = 0.375, c.f[2].ps0 = 0.125, call("KPADSetBtnRepeat", 0, 0, 0);
    call("KPADEnableDPD", 0, 0, 0);

    g_held.buttons = input::kTwo;
    bool good = step() >= 1 && ld32(kReport) == (input::kTwo | 0x80000000) && ld32(kReport + 4) == input::kTwo && !ld32(kReport + 8);
    std::vector<int> repeats;
    for (int i = 1; i <= 60; i++) if (step(), ld32(kReport) & 0x80000000) repeats.push_back(i);
    g_held.buttons = 0, step();
    good &= !ld32(kReport) && ld32(kReport + 8) == input::kTwo;
    check(good, "buttons are pressed and released");
    check(repeats.size() == 6 && repeats[0] >= 22 && repeats[0] <= 24 && repeats[5] - repeats[0] >= 36 && repeats[5] - repeats[0] <= 39, "a held button repeats after 0.375 s, then each 0.125 s");
    check(call("KPADRead", 1, kReport, 16) == 0 && ld8(kReport + 0x5D) == 0xFF && call("WPADProbe", 2, 0, 0) == ~0u, "there is one Remote");

    g_held.pointing = true, g_held.x = 0.5f, g_held.y = -0.25f, step();
    good = ld8(kReport + 0x5E) == 2 && ldf32(kReport + 0x20) == 0.25f && ldf32(kReport + 0x24) == -0.125f;
    g_held.pointing = false, step();
    check(good && ld8(kReport + 0x5E) == 0, "the pointer is seen while it is used");

    // The game keeps the acceleration of its last steps and looks for a dip and a rise by 1 g after it.
    for (int rate : {60, 120}) {
        c = new_console((uint32_t)(kSecond / (uint32_t)rate)), remote_start();
        int shakes = 0, since = 100;
        std::vector<float> last;
        for (int i = 0; i < 6 * rate; i++) {
            g_held.shake = i % (2 * rate) >= rate && i % (2 * rate) < rate + rate / 2;
            step();
            last.push_back(ldf32(kReport + 0x10));
            float low = 0, rise = 0;
            for (size_t k = last.size() > (size_t)rate / 4 ? last.size() - (size_t)rate / 4 : 0; k < last.size(); k++) low = std::min(low, last[k]), rise = std::max(rise, last[k] - low);
            if (rise >= 1 && since > rate / 2) shakes++;
            since = rise >= 1 ? 0 : since + 1;
        }
        check(shakes == 3, "each shake is felt once, at " + std::to_string(rate) + " steps a second");
        check(std::fabs(ldf32(kReport + 0x10) + 1) < 1e-3f, "the Remote lies still afterwards");
    }
    // The gauges of the action commands: all reports of a step, each time half of the sum so far, must go beyond 1 g on alternating sides.
    for (int rate : {60, 120}) {
        c = new_console((uint32_t)(kSecond / (uint32_t)rate)), remote_start(), g_held = {};
        const auto turns = [&](int steps, int axis) {
            int n = 0;
            float side = 1;
            for (int i = 0; i < steps; i++) {
                const uint32_t reports = step();
                float sum = 0;
                for (uint32_t k = 0; k < reports; k++) sum = (sum + ldf32(kReport + k * 0x84 + 0x0C + 4 * (uint32_t)axis)) / 2;
                if (sum * side > 1) side = -side, n++;
            }
            return n;
        };
        good = !turns(rate, 1) && !turns(rate, 2);
        for (int axis : {1, 2}) {
            g_held.shake = true, good &= turns(3 * rate, axis) >= 24;
            g_held.shake = false, turns(rate, axis), good &= !turns(rate, axis);
        }
        check(good, "a held shake fills the gauges, at " + std::to_string(rate) + " steps a second");
    }
    g_held = {}, g_held.acceleration[1] = -0.8f, g_held.acceleration[2] = 0.6f;
    for (int i = 0; i < 240; i++) step();
    check(std::fabs(ldf32(kReport + 0x54) - 0.8f) < 0.01f && std::fabs(ldf32(kReport + 0x58) + 0.6f) < 0.01f, "a tilted Remote says how far");
    g_player = nullptr;
}

}  // namespace

void input_tests() {
    recordings();
    controls();
    reports();
}
