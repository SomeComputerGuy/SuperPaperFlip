// SPDX-License-Identifier: MPL-2.0
// From controllers, keyboard, touch and mouse to the Remote of the game (remote.h). The window system hands in what it
// hears, on any thread; the game asks once in each of its steps.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>

#include "remote.h"

namespace input {

// What a controller's buttons do, named after the places that do it on Nintendo's controllers: kEast jumps. Which button that is on
// another controller is for desktop/pad_map.cpp and Android's InputMapper to say; they usually go by the letters printed on it.
enum PadButton : uint32_t {
    kSouth = 1 << 0, kEast = 1 << 1, kWest = 1 << 2, kNorth = 1 << 3,
    kPadUp = 1 << 4, kPadDown = 1 << 5, kPadLeft = 1 << 6, kPadRight = 1 << 7,
    kShoulderLeft = 1 << 8, kShoulderRight = 1 << 9, kTriggerLeft = 1 << 10, kTriggerRight = 1 << 11,
    kStart = 1 << 12, kSelect = 1 << 13,
    kFastForward = 1 << 14,  // no button of its own: what the player has chosen for it
    kPadButtons = 15
};

// What each button does.
struct Action {
    uint32_t buttons = 0;    // of the Remote
    bool shake = false;
    bool point = false;      // turns the pointer on and off
    bool fast = false;       // Remote::fast
};
struct Mapping {
    Action of[kPadButtons];
    Mapping();               // the usual one (layout.h)
};

struct Pad {
    uint32_t buttons = 0;           // PadButton
    float lx = 0, ly = 0, rx = 0, ry = 0;  // sticks, -1 to 1, to the right and down, without their dead zones
    bool one_stick = false;                // the one whose button turns the pointer on has no right stick
    bool keys = false;                     // a key does it
};

class Controls {
public:
    Controls();
    ~Controls();
    void set_mapping(const Mapping& mapping);

    void pad(const Pad& state);                   // when something changes
    void keys(uint32_t buttons, bool shake, bool point = false);  // the Remote's buttons that buttons on the screen hold down
    void tap(uint32_t buttons);                   // these for one step, whatever is held
    void touch(bool down, float x, float y);      // finger or mouse, as Remote::x and y
    // The controller's sensors: turning in degrees a second and acceleration in g, to the right, up and towards the
    // player; lying flat it feels 0, 1, 0. `seconds` since the report before.
    // turning: nullptr without a gyroscope
    void motion(const float turning[3], const float acceleration[3], float seconds);
    void forget_movement();                       // what was felt since the last read(): the game stood still
    void no_motion();                             // the controller is gone or has no sensors

    // How the Remote is held at `time` of the console's clock. What was pressed since the call before counts as pressed.
    Remote read(uint64_t time);

private:
    struct Motion;
    std::mutex mutex_;
    Mapping mapping_;
    Pad pad_;
    uint32_t keys_ = 0;
    bool key_shake_ = false, key_point_ = false;
    uint32_t pressed_ = 0, keys_pressed_ = 0;  // since the last read
    bool key_shaken_ = false;
    bool touched_ = false, touch_seen_ = true;
    void turn_pointer(bool steered);           // off if it is there, whatever brought it
    bool pointer_on_ = false, steered_ = false;  // the directions move it, as there is nothing else for it
    float x_ = 0, y_ = 0;                      // the pointer
    uint64_t pointer_until_ = 0;               // the right stick keeps it for so long
    std::unique_ptr<Motion> motion_;
    uint64_t time_ = 0;
};

}  // namespace input
