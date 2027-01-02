#include "pad_map.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

#include "../input/controls.h"

namespace desktop::pad_map {
namespace {

constexpr int kLentBase = -2;  // written in the place of a lent button: this minus the button
constexpr int kFirstFunctions = 15;  // before the others could be chosen
constexpr uint32_t kBits[kFunctions] = {input::kEast, input::kSouth, input::kShoulderRight, input::kWest, input::kNorth, input::kTriggerLeft, input::kTriggerRight, input::kShoulderLeft,
                                        0, input::kSelect, 0, input::kPadUp, input::kPadDown, input::kPadLeft, input::kPadRight,
                                        0, 0, 0, 0, 0, 0, 0, 0, input::kFastForward, 0, 0, 0};
constexpr struct { Function function; int key; } kMoreKeys[] = {
    {kJump, SDL_SCANCODE_K}, {kPlus, SDL_SCANCODE_KP_ENTER}, {kPlus, SDL_SCANCODE_BACKSPACE},
    {kUp, SDL_SCANCODE_W}, {kDown, SDL_SCANCODE_S}, {kLeft, SDL_SCANCODE_A}, {kRight, SDL_SCANCODE_D}};

Map with(std::initializer_list<std::pair<Function, int>> all) {
    Map m;
    for (const auto& [function, code] : all) m.code[function] = code;
    return m;
}

bool of_mouse(int code) { return (code > kMouse + SDL_BUTTON_LEFT && code < kMouse + 32) || code == kWheelUp || code == kWheelDown; }

bool of_pad(int code) { return code == kLeftTrigger || code == kRightTrigger || (code >= 0 && code < SDL_GAMEPAD_BUTTON_COUNT && code != SDL_GAMEPAD_BUTTON_GUIDE); }

// the numbers of a list, or none if one of them is damaged
std::vector<int> numbers(const std::string& s) {
    std::vector<int> all;
    for (const char *at = s.data(), *end = at + s.size(); at != end;) {
        int n = 0;
        const auto [next, error] = std::from_chars(at, end, n);
        if (error != std::errc() || (next != end && (*next != ',' || next + 1 == end))) return {};
        all.push_back(n);
        at = next == end ? end : next + 1;
    }
    return all;
}

}  // namespace

Map by_place(bool right_stick) {
    Map m = with({{kJump, SDL_GAMEPAD_BUTTON_EAST}, {kPixl, SDL_GAMEPAD_BUTTON_SOUTH}, {kFlipToo, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {kQuick, SDL_GAMEPAD_BUTTON_WEST}, {kFlip, SDL_GAMEPAD_BUTTON_NORTH},
                  {kShake, kLeftTrigger}, {kShakeToo, kRightTrigger}, {kPointer, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {kOptions, SDL_GAMEPAD_BUTTON_START}, {kPlus, SDL_GAMEPAD_BUTTON_BACK},
                  {kUp, SDL_GAMEPAD_BUTTON_DPAD_UP}, {kDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {kLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {kRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}});
    if (right_stick) m.code[kPointer] = kNone;
    m.code[kMap] = right_stick ? SDL_GAMEPAD_BUTTON_LEFT_SHOULDER : std::exchange(m.code[kFlipToo], kNone);
    return m;
}

Map by_letters(bool right_stick, const std::array<int, 4>& letter) {
    Map m = by_place(right_stick);
    if (std::ranges::find(letter, kNone) != letter.end()) return m;
    constexpr Function kABXY[] = {kJump, kPixl, kFlip, kQuick};
    for (int i = 0; i < 4; i++) m.code[kABXY[i]] = letter[i];
    return m;
}

Map with_faces(const Map& map, const Map& faces, const Map& usual) {
    Map m = map;
    const auto borrowed = [&](int i) { return usual.code[i] == kNone && map.code[i] != kNone; };
    for (int i = 0; i < kFunctions; i++)
        if (borrowed(i)) m.assign(i, map.code[i], usual);  // gives it back
    for (const int f : {kJump, kPixl, kFlip, kQuick}) m.assign(f, faces.code[f], usual);
    const auto borrow = [&](int i) {
        if (borrowed(i) && !m.shuts_settings(i, map.code[i], usual)) m.assign(i, map.code[i], usual);
    };
    borrow(kOptionsToo);  // first: with it another one may have the button of kOptions
    for (int i = 0; i < kFunctions; i++)
        if (i != kOptionsToo) borrow(i);
    return m;
}

int Map::function(int wanted) const {
    const auto at = wanted == kNone ? code.end() : std::ranges::find(code, wanted);
    return at == code.end() ? kNone : (int)(at - code.begin());
}

void Map::give_back(int f) {
    const int back = std::exchange(code[f], kNone);
    if (const auto at = back == kNone ? lent.end() : std::ranges::find(lent, back); at != lent.end()) {
        *at = kNone;
        code[at - lent.begin()] = back;
    }
}

void Map::assign(int f, int to, const Map& usual) {
    const auto borrows = [&](int i) { return i != kNone && usual.code[i] == kNone; };
    const int had = function(to);
    if (borrows(f)) give_back(f);
    if (borrows(had)) give_back(had);
    if (had == f) return;
    if (const int owner = function(to); owner != kNone) {
        code[owner] = code[f];
        lent[owner] = borrows(f) ? to : lent[f];
    }
    code[f] = to;
    lent[f] = kNone;
}

int Map::loses(int f, int to, const Map& usual) const {
    Map after = *this;
    after.assign(f, to, usual);
    for (int i = 0; i < kFunctions; i++)
        if (i != f && code[i] != kNone && after.code[i] == kNone) return i;
    return kNone;
}

bool Map::shuts_settings(int f, int to, const Map& usual) const {
    Map after = *this;
    after.assign(f, to, usual);
    return opens_settings() && !after.opens_settings();
}

uint32_t bits(int function) { return function == kNone ? 0 : kBits[function]; }
bool of_the_app(int function) { return (function >= kSaveState && function <= kFullscreen) || function == kNextCharacter || function == kNextPixl || function == kMap || function == kOptions || function == kOptionsToo; }

Map usual_keys() {
    return with({{kJump, SDL_SCANCODE_SPACE}, {kPixl, SDL_SCANCODE_J}, {kFlipToo, SDL_SCANCODE_I}, {kQuick, SDL_SCANCODE_L}, {kFlip, SDL_SCANCODE_F}, {kShake, SDL_SCANCODE_R}, {kPointer, SDL_SCANCODE_Q},
                 {kPlus, SDL_SCANCODE_RETURN}, {kUp, SDL_SCANCODE_UP}, {kDown, SDL_SCANCODE_DOWN}, {kLeft, SDL_SCANCODE_LEFT}, {kRight, SDL_SCANCODE_RIGHT}, {kMap, SDL_SCANCODE_M}});
}

bool key_assignable(int code) {
    if (code >= SDL_SCANCODE_COUNT) return of_mouse(code);
    return code > SDL_SCANCODE_UNKNOWN && code != SDL_SCANCODE_ESCAPE && code != SDL_SCANCODE_F11 && code != SDL_SCANCODE_LALT && code != SDL_SCANCODE_LGUI && code != SDL_SCANCODE_RGUI;
}

std::vector<int> more_keys(const Map& keys, int function) {
    std::vector<int> all;
    for (const auto& k : kMoreKeys)
        if (k.function == function && keys.function(k.key) == kNone) all.push_back(k.key);
    return all;
}

std::string write(const Map& map) {
    std::string s;
    for (int i = 0; i < kFunctions; i++) s += (i ? "," : "") + std::to_string(map.lent[i] == kNone ? map.code[i] : kLentBase - map.lent[i]);
    return s;
}

std::optional<Map> read(const std::string& s, const Map& usual, bool keys) {
    const std::vector<int> all = numbers(s);
    if (all.size() < kFirstFunctions || all.size() > kFunctions) return std::nullopt;
    Map m;
    for (size_t i = 0; i < all.size(); i++) {
        const int code = all[i] < kNone ? kLentBase - all[i] : all[i];
        if (code != kNone && !(keys ? key_assignable(code) : of_pad(code))) return std::nullopt;
        (all[i] < kNone ? m.lent : m.code)[i] = code;
    }
    for (size_t i = all.size(); i < kFunctions; i++) {
        const int code = usual.code[i], holder = m.function(code);
        if (code == kNone || std::ranges::find(m.lent, code) != m.lent.end()) continue;
        if (holder == kNone) m.code[i] = code;
        else if (usual.code[holder] == kNone) m.lent[i] = code;
    }
    return m;
}

MenuButtons menu_buttons(const Map& map, const Map& usual) {
    const int a = usual.code[kJump], b = usual.code[kPixl], pixl = map.code[kPixl];
    const int select = map.code[kJump] == b ? b : a;
    const bool on_the_right = pixl >= SDL_GAMEPAD_BUTTON_SOUTH && pixl <= SDL_GAMEPAD_BUTTON_NORTH;
    return {select, on_the_right && pixl != select ? pixl : select == a ? b : a};
}

MapButtons map_buttons(const Map& map, const Map& usual) {
    const MenuButtons menu = menu_buttons(map, usual);
    MapButtons b{menu.select, menu.back, kNone, kNone};
    for (const int f : {kQuick, kFlip, kPixl, kJump})
        if (const int code = usual.code[f]; code != b.select && code != b.back) (b.mario == kNone ? b.mario : b.guide) = code;
    return b;
}

Push scaled(Push p, const Zone& zone) {
    const float length = std::hypot(p.x, p.y), dead = (float)zone.dead / 100;
    if (length <= dead) return {};
    const float s = std::min(1.0f, (length - dead) / ((float)zone.full / 100 - dead)) / length;
    return {p.x * s, p.y * s};
}

std::string write(const Sticks& s) {
    return std::to_string(s.left.dead) + "," + std::to_string(s.left.full) + "," + std::to_string(s.right.dead) + "," + std::to_string(s.right.full);
}

Sticks read_sticks(const std::string& s) {
    const std::vector<int> n = numbers(s);
    if (n.size() != 4) return {};
    for (int i = 0; i < 4; i++)
        if (i % 2 ? n[i] < kFullLeast || n[i] > 100 : n[i] < 0 || n[i] > kDeadMost) return {};
    return {{n[0], n[1]}, {n[2], n[3]}};
}

}  // namespace desktop::pad_map
