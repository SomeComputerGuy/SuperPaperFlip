// SPDX-License-Identifier: MPL-2.0
#include "save_file.h"

#include <algorithm>
#include <string_view>

namespace console::save_file {
namespace {

constexpr size_t kSum = 0x25B0;
constexpr uint32_t kSumOfSums = 4 * 0xFF;  // the bytes of the sum and of its reverse, which belong to it
constexpr uint8_t kUnused = 1, kBroken = 2;

uint32_t half(const std::vector<uint8_t>& s, size_t at) { return (uint32_t)s[at] << 8 | s[at + 1]; }
uint32_t word(const std::vector<uint8_t>& s, size_t at) { return half(s, at) << 16 | half(s, at + 2); }

uint32_t sum(const std::vector<uint8_t>& s) {
    uint32_t all = kSumOfSums;
    for (size_t i = 0; i < kSum; i++) all += s[i];
    return all;
}

// `count` numbers, `step` bytes apart: 0 or first to last
bool within(const std::vector<uint8_t>& s, size_t at, int count, size_t step, uint32_t first, uint32_t last) {
    for (int i = 0; i < count; i++)
        if (const uint32_t n = half(s, at + i * step); n && (n < first || n > last)) return false;
    return true;
}

}  // namespace

bool is_one(const std::string& name) { return name.size() == 10 && name.starts_with("wiimario0") && name[9] >= '0' && name[9] < '0' + kFiles; }

bool is_earlier(const std::string& folder) {
    constexpr std::string_view kName = "before-00000000-000000";
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (folder.size() < kName.size()) return false;
    for (size_t i = 0; i < kName.size(); i++)
        if (kName[i] == '0' ? !digit(folder[i]) : folder[i] != kName[i]) return false;
    std::string_view more = std::string_view(folder).substr(kName.size());
    if (const size_t dot = more.find('.'); dot != more.npos) {
        if (more.size() != dot + 5 || !more.substr(dot).starts_with(".R8P")) return false;
        more = more.substr(0, dot);
    }
    return more.empty() || (more.size() > 1 && more[0] == '-' && std::all_of(more.begin() + 1, more.end(), digit));
}

Look look(const std::vector<uint8_t>& s) {
    Look l;
    if (s.size() != kSize || word(s, kSum) != sum(s) || word(s, kSum + 4) != ~word(s, kSum) || s[1] & kBroken) return l;
    l.state = s[1] & kUnused ? State::Unused : State::Used;
    if (l.state == State::Unused) return l.sound = true, l;
    l.level = (int)word(s, 0x1B14), l.coins = (int)word(s, 0x1B2C);
    l.minutes = (int)(word(s, 0x1C) / 3600);  // the game counts its steps, 60 a second, and goes on counting where a save is loaded
    for (size_t i = 0x4C; i < 0x6C && s[i] > ' ' && s[i] <= '~'; i++) l.room += (char)s[i];
    // key items, items, stored items; characters and Pixls, whose number is in the second half
    l.sound = l.level >= 1 && l.level <= 99 && within(s, 0x1B30, 32, 2, 16, 64) && within(s, 0x1B70, 10, 2, 65, 215) && within(s, 0x1B84, 32, 2, 65, 215) &&
              within(s, 0x1BC6, 4, 4, 216, 219) && within(s, 0x1BD6, 12, 4, 220, 231);
    return l;
}

std::vector<uint8_t> unused() {
    std::vector<uint8_t> s(kSize);
    s[1] = kUnused;
    const uint32_t all = sum(s);
    for (int i = 0; i < 4; i++) s[kSum + i] = (uint8_t)(all >> (24 - 8 * i)), s[kSum + 4 + i] = (uint8_t)~s[kSum + i];
    return s;
}

std::vector<uint8_t> damaged() {
    std::vector<uint8_t> s(kSize);
    s[4] = 1;  // with a sum of 0
    return s;
}

}  // namespace console::save_file
