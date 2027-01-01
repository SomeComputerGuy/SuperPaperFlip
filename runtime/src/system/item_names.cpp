// SPDX-License-Identifier: MPL-2.0
#include "item_names.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "runtime.h"

namespace item_names {
namespace {

constexpr uint32_t kText = 4, kCount = 8, kPlaces = 0xC, kNameKey = 0x10;  // of the first message file; of an item

void add(std::string& out, uint32_t c) {
    if (c < 0x80) out += (char)c;
    else if (c < 0x800) out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 63));
    else out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 63)), out += (char)(0x80 | (c & 63));
}

constexpr char16_t kShiftJis[] =
#include "shift_jis.inc"
    ;
constexpr uint32_t kOfRow = 94, kRows = 84;
static_assert(std::size(kShiftJis) == kOfRow * kRows + 1);

std::string from_western(std::string_view text) {
    std::string out;
    for (unsigned char c : text) add(out, c);
    return out;
}
bool is_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i++];
        int more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : -1;
        if (more < 0) return false;
        for (; more; more--)
            if (i == s.size() || ((unsigned char)s[i++] & 0xC0) != 0x80) return false;
    }
    return true;
}
std::string_view find(uint32_t messages, std::string_view key) {
    const uint32_t text = ld32(messages + kText), count = ld32(messages + kCount), places = ld32(messages + kPlaces);
    if (!text || !count || !places) return {};
    const uint32_t list = ld32(places);
    for (uint32_t low = 0, high = count; low < high;) {
        const uint32_t middle = (low + high) / 2;
        const int order = key.compare((const char*)ppc_ptr(text + ld32(list + 8 * middle)));
        if (!order) return (const char*)ppc_ptr(text + ld32(list + 8 * middle + 4));
        if (order < 0) high = middle;
        else low = middle + 1;
    }
    return {};
}

}  // namespace

std::string from_japanese(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        const uint32_t first = (unsigned char)text[i];
        if (first < 0x80) {
            add(out, first);
        } else if (first >= 0xA1 && first <= 0xDF) {
            add(out, first - 0xA1 + 0xFF61);  // narrow Katakana
        } else {
            const uint32_t second = ++i < text.size() ? (unsigned char)text[i] : 0, row = 2 * (first - (first < 0xA0 ? 0x81 : 0xC1)) + (second >= 0x9F);
            const uint32_t place = second >= 0x9F ? second - 0x9F : second - 0x40 - (second > 0x7F);
            const uint32_t letter = first > 0x80 && row < kRows && place < kOfRow && second != 0x7F ? kShiftJis[kOfRow * row + place] : ' ';
            add(out, letter == ' ' ? '?' : letter);
        }
    }
    return out;
}

std::string plain(std::string_view text, bool japanese) {
    std::string out;
    int depth = 0;
    for (char c : text)
        if (c == '<') depth++;
        else if (c == '>') depth = 0;
        else if (!depth) out += c;
    return japanese || is_utf8(out) ? out : from_western(out);
}

std::string message(uint32_t messages, std::string_view key) {
    const std::string_view mario = find(messages, "in_pc_mario");
    const bool japanese = !mario.empty() && mario[0] == '\x83';
    const std::string text = plain(find(messages, key), japanese);
    return japanese ? from_japanese(text) : text;
}

std::string name(uint32_t messages, uint32_t entry) {
    const uint32_t key = ld32(entry + kNameKey);
    return key ? message(messages, (const char*)ppc_ptr(key)) : "";
}

}  // namespace item_names
