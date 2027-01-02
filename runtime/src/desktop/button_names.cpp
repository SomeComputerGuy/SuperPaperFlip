#include "button_names.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "../ui/texts.h"

namespace desktop::button_names {
namespace {

using pad_map::kLeftTrigger, pad_map::kNone, pad_map::kRightTrigger;
using ui::text;

constexpr int kFace[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
constexpr int kNintendo = 0x057E, kWiiRemote = 0x0306, kWiiUPro = 0x0330;
constexpr int kNvidia = 0x0955;  // whose controllers SDL has no type for
constexpr SDL_GamepadButtonLabel kLetters[] = {SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_X, SDL_GAMEPAD_BUTTON_LABEL_Y};
constexpr SDL_GamepadButtonLabel kProLetters[] = {SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_Y, SDL_GAMEPAD_BUTTON_LABEL_X};
constexpr SDL_GamepadButtonLabel kRightJoyCon[] = {SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_X, SDL_GAMEPAD_BUTTON_LABEL_B, SDL_GAMEPAD_BUTTON_LABEL_Y};

const char* letter(SDL_GamepadButtonLabel l) {
    switch (l) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    default: return nullptr;
    }
}

int bit_of(int button) { return button < kLeftTrigger ? button : SDL_GAMEPAD_BUTTON_COUNT + button - kLeftTrigger; }

// The menu's font has neither PlayStation's signs nor the minus sign: one of them would bring the whole sentence in another font.
std::string word(const std::string& mark) {
    static constexpr const char* kWords[][2] = {{"\u2715", "btn_cross"}, {"\u25CB", "btn_circle"}, {"\u25A1", "btn_square"}, {"\u25B3", "btn_triangle"}};
    for (const auto& w : kWords)
        if (mark == w[0]) return text(w[1]);
    return mark == "\u2212" ? "\u2013" : mark;
}

pad_map::Map for_remote(const Pad& pad, pad_map::Map m) {
    if (!pad.wii_remote) return m;
    if (pad.sideways) m.code[pad_map::kJump] = SDL_GAMEPAD_BUTTON_NORTH, m.code[pad_map::kPixl] = SDL_GAMEPAD_BUTTON_WEST, m.code[pad_map::kFlip] = SDL_GAMEPAD_BUTTON_EAST, m.code[pad_map::kQuick] = SDL_GAMEPAD_BUTTON_SOUTH;
    m.code[pad_map::kMap] = m.code[pad_map::kFlipToo] = kNone;
    return m;
}

}  // namespace

Pad describe(SDL_Gamepad* p) {
    Pad d;
    if (!p) return d;
    char guid[33];
    SDL_GUIDToString(SDL_GetJoystickGUID(SDL_GetGamepadJoystick(p)), guid, sizeof guid);
    const char* name = SDL_GetGamepadName(p);
    d.id = SDL_GetGamepadID(p);
    d.key = guid;
    d.name = name ? name : "?";
    d.type = SDL_GetGamepadType(p);
    d.one_stick = !SDL_GamepadHasAxis(p, SDL_GAMEPAD_AXIS_RIGHTX);
    for (int i = 0; i < 4; i++) d.face[i] = SDL_GetGamepadButtonLabel(p, (SDL_GamepadButton)kFace[i]);
    d.has = 0;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) d.has |= (uint32_t)SDL_GamepadHasButton(p, (SDL_GamepadButton)b) << b;
    d.has |= (uint32_t)SDL_GamepadHasAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) << bit_of(kLeftTrigger) | (uint32_t)SDL_GamepadHasAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) << bit_of(kRightTrigger);
    // held sideways: SDL gives a single Joy-Con the letters of a whole controller
    if (d.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT) std::ranges::fill(d.face, SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN);
    const int vendor = SDL_GetGamepadVendor(p), product = SDL_GetGamepadProduct(p);
    // SDL calls the Wii's and the Wii U's controllers standard ones, with an A at the bottom, where they have the B
    if (vendor == kNintendo && (product == kWiiRemote || product == kWiiUPro)) {
        d.type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
        std::ranges::copy(kProLetters, d.face);
        // newer Wii Remotes have the Wii U Pro Controller's number, and Linux gives each controller at the plug a name of its own
        const char* own = SDL_GetJoystickName(SDL_GetGamepadJoystick(p));
        const std::string called = own ? own : "";
        const auto says = [&](const char* s) { return called.find(s) != called.npos; };
        d.wii_remote = says("Wii Remote") && !says("Classic") && !says("Pro Controller");
        d.sideways = d.wii_remote && !says("Nunchuk");
        if (d.wii_remote) d.face[2] = d.face[3] = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    }
    if (d.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT) std::ranges::copy(kRightJoyCon, d.face);
    if (vendor == kNvidia) std::ranges::copy(kLetters, d.face);
    d.known = vendor == kNvidia || (d.type != SDL_GAMEPAD_TYPE_UNKNOWN && d.type != SDL_GAMEPAD_TYPE_STANDARD);
    return d;
}

bool is_sony(const Pad& pad) { return pad.face[0] == SDL_GAMEPAD_BUTTON_LABEL_CROSS; }

Pad like(Style style) {
    Pad p;
    p.known = true;
    p.type = style == Style::Xbox ? SDL_GAMEPAD_TYPE_XBOXONE : style == Style::PlayStation ? SDL_GAMEPAD_TYPE_PS5 : SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
    if (style == Style::PlayStation) p.face[0] = SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    else std::ranges::copy(style == Style::Xbox ? kLetters : kProLetters, p.face);
    return p;
}

pad_map::Map by_place(const Pad& pad) { return for_remote(pad, pad_map::by_place(!pad.key.empty() && !pad.one_stick)); }

pad_map::Map usual(const Pad& pad) {
    if (pad.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT) return by_place(pad);  // arrows, and on a Switch the right one is A
    std::array<int, 4> at;
    for (int i = 0; i < 4; i++) at[i] = kFace[i];
    for (int i = 0; i < 4 && std::ranges::find(pad.face, kLetters[0]) != std::end(pad.face); i++) {
        const auto* found = std::ranges::find(pad.face, kLetters[i]);
        at[i] = found == std::end(pad.face) ? kNone : kFace[found - pad.face];
    }
    return for_remote(pad, pad_map::by_letters(!pad.key.empty() && !pad.one_stick, at));
}

// The usual names of the maker's buttons: no controller tells what is printed on it
std::string short_mark(const Pad& pad, int button) {
    enum Maker { Other, Sony, Nintendo, JoyCons, LeftJoyCon, RightJoyCon, GameCube, Steam, WiiRemote, Makers };
    static constexpr const char *kShapes[] = {"\u2715", "\u25CB", "\u25A1", "\u25B3"}, *kUsual[] = {"A", "B", "X", "Y"}, *kRemote[] = {"B", "A", "1", "2"}, *kArrows[] = {"\u2191", "\u2193", "\u2190", "\u2192"},
                                 *kSideways[] = {"\u2193", "\u2192", "\u2190", "\u2191"};
    static constexpr int kButtons[] = {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kLeftTrigger, kRightTrigger, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK,
                                       SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_MISC1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2,
                                       SDL_GAMEPAD_BUTTON_MISC2, SDL_GAMEPAD_BUTTON_MISC3, SDL_GAMEPAD_BUTTON_MISC4, SDL_GAMEPAD_BUTTON_MISC5, SDL_GAMEPAD_BUTTON_MISC6, SDL_GAMEPAD_BUTTON_TOUCHPAD};
    static constexpr const char* kNames[Makers][std::size(kButtons)] = {
        {"LB", "RB", "LT", "RT", "Select", "Start", "L3", "R3", "Share", "P1", "P3", "P2", "P4", "M2", "M3", "M4", "M5", "M6", "Touchpad"},
        {"L1", "R1", "L2", "R2", "Create", "Options", "L3", "R3", "Mic", "RB", "LB", "R Fn", "L Fn", "M2", "M3", "M4", "M5", "M6", "Touchpad"},
        {"L", "R", "ZL", "ZR", "\u2212", "+", "L3", "R3", "Capture", "GR", "GL", "P2", "P4", "C", "M3", "M4", "M5", "M6", "Touchpad"},
        {"L", "R", "ZL", "ZR", "\u2212", "+", "L3", "R3", "Capture", "R SR", "L SL", "R SL", "L SR", "C", "M3", "M4", "M5", "M6", "Touchpad"},
        {"SL", "SR", "ZL", "", "", "\u2212", "L3", "", "Capture", "", "L", "", "ZL", "", "", "", "", "", ""},
        {"SL", "SR", "", "ZR", "", "+", "R3", "", "", "R", "", "ZR", "", "C", "", "", "", "", ""},
        {"ZL", "Z", "L", "R", "\u2212", "Start", "L3", "R3", "Capture", "P1", "P3", "P2", "P4", "C", "L", "R", "M5", "M6", "Touchpad"},
        {"L1", "R1", "L2", "R2", "Select", "Start", "L3", "R3", "QAM", "R4", "L4", "R5", "L5", "M2", "M3", "M4", "M5", "M6", "Touchpad"},
        {"C", "", "Z", "", "\u2212", "+"}};
    if (button == kNone || !(pad.has >> bit_of(button) & 1)) return "";
    const Maker maker = pad.wii_remote                                               ? WiiRemote
                        : pad.type == SDL_GAMEPAD_TYPE_GAMECUBE                      ? GameCube
                        : pad.type == SDL_GAMEPAD_TYPE_STEAM                         ? Steam
                        : pad.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT   ? LeftJoyCon
                        : pad.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT  ? RightJoyCon
                        : pad.type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR   ? JoyCons
                        : is_sony(pad)                                               ? Sony
                        : pad.face[0] == SDL_GAMEPAD_BUTTON_LABEL_B                  ? Nintendo
                                                                                     : Other;
    for (int f = 0; f < 4; f++)
        if (button == kFace[f]) return maker == Sony ? kShapes[f] : maker == LeftJoyCon ? kSideways[f] : maker == WiiRemote ? kRemote[f] : letter(pad.face[f]) ? letter(pad.face[f]) : kUsual[f];
    if (button >= SDL_GAMEPAD_BUTTON_DPAD_UP && button <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT) return kArrows[button - SDL_GAMEPAD_BUTTON_DPAD_UP];
    static constexpr struct {
        SDL_GamepadType type;
        const char *back, *start;
    } kSmall[] = {{SDL_GAMEPAD_TYPE_XBOXONE, "View", "Menu"}, {SDL_GAMEPAD_TYPE_XBOX360, "Back", "Start"}, {SDL_GAMEPAD_TYPE_PS4, "Share", "Options"}, {SDL_GAMEPAD_TYPE_PS3, "Select", "Start"}};
    for (const auto& s : kSmall)
        if (pad.type == s.type && (button == SDL_GAMEPAD_BUTTON_BACK || button == SDL_GAMEPAD_BUTTON_START)) return button == SDL_GAMEPAD_BUTTON_BACK ? s.back : s.start;
    const auto* at = std::ranges::find(kButtons, button);
    const char* name = at == std::end(kButtons) ? nullptr : kNames[maker][at - kButtons];
    return name ? name : "";
}

std::string mark(const Pad& pad, int button) {
    static constexpr struct {
        const char *letter, *shape;
    } kBoth[] = {{"A", "btn_cross"}, {"B", "btn_circle"}, {"X", "btn_square"}, {"Y", "btn_triangle"}};
    const std::string name = short_mark(pad, button);
    if (!pad.key.empty()) return name.empty() ? "\u2014" : word(name);
    for (int i = 0; i < 4; i++)
        if (button == kFace[i]) return std::string(kBoth[i].letter) + " / " + text(kBoth[i].shape);
    switch (button) {
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "L1 / LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "R1 / RB";
    case kLeftTrigger: return "L2 / LT";
    case kRightTrigger: return "R2 / RT";
    case SDL_GAMEPAD_BUTTON_BACK: return "Select / View";
    case SDL_GAMEPAD_BUTTON_START: return "Start / Menu";
    default: return name.empty() ? "\u2014" : name;
    }
}

std::string place(const Pad& pad, int button) {
    static constexpr const char* kPlaces[] = {"btn_bottom", "btn_right", "btn_left", "btn_top"};
    for (int i = 0; i < 4 && !pad.wii_remote; i++)
        if (button == kFace[i]) return text(kPlaces[i], {mark(pad, button)});
    return mark(pad, button);
}

std::string key(int code) {
    switch (code) {
    case kNone: return "\u2014";
    case pad_map::kWheelUp: return text("wheel_up");
    case pad_map::kWheelDown: return text("wheel_down");
    case pad_map::kMouse + SDL_BUTTON_RIGHT: return text("mouse_right");
    case pad_map::kMouse + SDL_BUTTON_MIDDLE: return text("mouse_middle");
    case SDL_SCANCODE_UP: return "\u2191";
    case SDL_SCANCODE_DOWN: return "\u2193";
    case SDL_SCANCODE_LEFT: return "\u2190";
    case SDL_SCANCODE_RIGHT: return "\u2192";
    default: break;
    }
    if (code > pad_map::kMouse) return text("mouse_other", {std::to_string(code - pad_map::kMouse)});
    const std::string name = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)code, SDL_KMOD_NONE, false));
    return name.empty() ? SDL_GetScancodeName((SDL_Scancode)code) : name;
}

std::vector<std::string> functions() {
    using namespace pad_map;
    std::vector<std::string> n = ui::text_list("pad_functions");
    n.resize(kFunctions);
    n[kFlipToo] = text("pad_second", {n[kFlip]});
    n[kShakeToo] = text("pad_second", {n[kShake]});
    n[kOptionsToo] = text("pad_second", {n[kOptions]});
    std::ranges::copy(ui::text_list("pad_point_ways"), n.begin() + kPointUp);
    static constexpr const char* kActions[] = {"act_save_state", "act_load_state", "act_mute", "pc_fullscreen", "act_fast", "act_next_character", "act_next_pixl", "page_level_map"};
    for (int i = 0; i < (int)std::size(kActions); i++) n[kSaveState + i] = text(kActions[i]);
    return n;
}

}  // namespace desktop::button_names
