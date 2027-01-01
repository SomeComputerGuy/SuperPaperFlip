// SPDX-License-Identifier: MPL-2.0
#include "controls.h"
#include "layout.h"

#include <algorithm>
#include <cmath>

#include "../../third_party/GamepadMotionHelpers/GamepadMotion.hpp"

namespace input {
namespace {

constexpr float kTicksPerSecond = 60'750'000;
constexpr float kStickIsPressed = 0.41f;   // half way with the usual dead zone; each direction alone, so that a stick pushed up a little askew is only "up"
constexpr float kPointerSpeed = 2.0f;      // of the right stick: once across the picture in a second
constexpr float kPointerTurn = 1 / 20.0f;  // turning by 20 degrees: half the picture
constexpr uint64_t kPointerStays = uint64_t(2 * kTicksPerSecond);  // after the right stick is let go, so that its thumb can press a button
constexpr float kMostTilt = 0.8f;          // of the left stick, about 45 degrees
constexpr float kShakeStarts = 1.2f, kShakeEnds = 0.5f;  // g, beside gravity

}  // namespace

struct Controls::Motion {
    // Gyroscopes turn a little at rest, too: the library finds out how much while the controller lies still.
    Motion() { sensors.SetCalibrationMode(GamepadMotionHelpers::CalibrationMode::Stillness | GamepadMotionHelpers::CalibrationMode::SensorFusion); }
    GamepadMotion sensors;
    bool there = false, turns = false;     // turns: there is a gyroscope
    bool shaking = false, shaken = false;  // now, and since the last read
    float x = 0, y = 0;                    // the pointer's way since the last read
};

Mapping::Mapping() {
    for (const auto& l : kPadLayout) of[__builtin_ctz(l.button)] = l.action;
}

Controls::Controls() : motion_(std::make_unique<Motion>()) {}
Controls::~Controls() = default;

void Controls::set_mapping(const Mapping& mapping) {
    const std::lock_guard<std::mutex> lock(mutex_);
    mapping_ = mapping;
}

void Controls::turn_pointer(bool steered) {
    pointer_on_ = !pointer_on_ && time_ >= pointer_until_;
    pointer_until_ = 0, steered_ = steered;
}

void Controls::pad(const Pad& state) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const uint32_t fresh = state.buttons & ~pad_.buttons;
    pressed_ |= fresh;
    for (uint32_t i = 0; i < kPadButtons; i++) if (fresh >> i & 1 && mapping_.of[i].point) turn_pointer(state.keys || (state.one_stick && !motion_->turns));
    pad_ = state;
}

void Controls::keys(uint32_t buttons, bool shake, bool point) {
    const std::lock_guard<std::mutex> lock(mutex_);
    keys_pressed_ |= buttons & ~keys_, key_shaken_ |= shake;
    if (point && !key_point_) turn_pointer(true);
    keys_ = buttons, key_shake_ = shake, key_point_ = point;
}

void Controls::tap(uint32_t buttons) {
    const std::lock_guard<std::mutex> lock(mutex_);
    keys_pressed_ |= buttons;
}

void Controls::touch(bool down, float x, float y) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (down) x_ = std::clamp(x, -1.0f, 1.0f), y_ = std::clamp(y, -1.0f, 1.0f), touch_seen_ = false, pointer_until_ = 0;
    touched_ = down;
}

void Controls::motion(const float turning[3], const float acceleration[3], float seconds) {
    const std::lock_guard<std::mutex> lock(mutex_);
    Motion& m = *motion_;
    constexpr float kNone[3] = {};
    m.there = true, m.turns = turning;
    if (!turning) turning = kNone;
    m.sensors.ProcessMotion(turning[0], turning[1], turning[2], acceleration[0], acceleration[1], acceleration[2], seconds);
    float x, y, z;
    m.sensors.GetProcessedAcceleration(x, y, z);
    const float push = std::sqrt(x * x + y * y + z * z);
    m.shaking = push > (m.shaking ? kShakeEnds : kShakeStarts), m.shaken |= m.shaking;
    float up, left;  // around the axes to the right and up
    m.sensors.GetPlayerSpaceGyro(up, left);
    m.x -= left * seconds * kPointerTurn, m.y -= up * seconds * kPointerTurn;
}

void Controls::forget_movement() {
    const std::lock_guard<std::mutex> lock(mutex_);
    motion_->x = motion_->y = 0, motion_->shaken = false;
}

void Controls::no_motion() {
    const std::lock_guard<std::mutex> lock(mutex_);
    motion_ = std::make_unique<Motion>();
}

Remote Controls::read(uint64_t time) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const float seconds = time_ && time > time_ ? std::min((float)(time - time_) / kTicksPerSecond, 0.1f) : 0;
    time_ = time;

    Remote r;
    r.buttons = keys_ | keys_pressed_, r.shake = key_shake_ || key_shaken_;
    for (uint32_t i = 0, held = pad_.buttons | pressed_; i < kPadButtons; i++)
        if (held >> i & 1) r.buttons |= mapping_.of[i].buttons, r.shake |= mapping_.of[i].shake, r.fast |= mapping_.of[i].fast;
    if (std::fabs(pad_.lx) >= kStickIsPressed) r.buttons |= pad_.lx < 0 ? kLeft : kRight;
    if (std::fabs(pad_.ly) >= kStickIsPressed) r.buttons |= pad_.ly < 0 ? kUp : kDown;
    if (std::fabs(pad_.lx) >= kStickIsPressed || std::fabs(pad_.ly) >= kStickIsPressed) r.stick_x = pad_.lx, r.stick_y = pad_.ly;
    // a directional pad cannot be pressed on two opposite sides
    if ((r.buttons & (kLeft | kRight)) == (kLeft | kRight)) r.buttons &= ~(kLeft | kRight);
    if ((r.buttons & (kUp | kDown)) == (kUp | kDown)) r.buttons &= ~(kUp | kDown);

    // The game takes pointing for an action, so it is only told while the player does it.
    float dx = pad_.rx, dy = pad_.ry;
    if (pointer_on_ && steered_) {
        if (dx == 0) dx = r.buttons & kLeft ? -1.0f : r.buttons & kRight ? 1.0f : 0.0f;
        if (dy == 0) dy = r.buttons & kUp ? -1.0f : r.buttons & kDown ? 1.0f : 0.0f;
        r.buttons &= ~(kLeft | kRight | kUp | kDown);
    }
    if (dx != 0 || dy != 0) pointer_until_ = time + kPointerStays;
    else if (r.buttons & (kLeft | kRight | kUp | kDown)) pointer_until_ = 0;  // walking on
    pointer_until_ = std::min(pointer_until_, time + kPointerStays);  // a state may be from an earlier time
    r.pointing = touched_ || !touch_seen_ || pointer_on_ || time < pointer_until_;
    if (!touched_ && touch_seen_) {
        x_ += dx * seconds * kPointerSpeed, y_ += dy * seconds * kPointerSpeed;
        if (pointer_on_) x_ += motion_->x, y_ += motion_->y;
        x_ = std::clamp(x_, -1.0f, 1.0f), y_ = std::clamp(y_, -1.0f, 1.0f);
    }
    if (r.pointing) r.x = x_, r.y = y_;

    if (motion_->there) {
        float x, y, z;  // which way is down
        motion_->sensors.GetGravity(x, y, z);
        if (const float size = std::sqrt(x * x + y * y + z * z); size > 0) r.acceleration[0] = -z / size, r.acceleration[1] = y / size, r.acceleration[2] = x / size;
        r.shake |= motion_->shaking || motion_->shaken;
    } else if (const float lean = pad_.lx * kMostTilt; lean != 0) {
        r.acceleration[1] = -std::sqrt(1 - lean * lean), r.acceleration[2] = lean;
    }
    pressed_ = keys_pressed_ = 0, key_shaken_ = false, touch_seen_ = true;
    motion_->x = motion_->y = 0, motion_->shaken = false;
    return r;
}

}  // namespace input
