// SPDX-License-Identifier: MPL-2.0
#include "item_names.h"

#include <algorithm>
#include <cstring>

#include "runtime.h"

namespace item_names {
namespace {

constexpr uint32_t kText = 4, kCount = 8, kPlaces = 0xC, kNameKey = 0x10;  // of the first message file; of an item

void add(std::string& out, uint32_t c) {
    if (c < 0x80) out += (char)c;
    else if (c < 0x800) out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 63));
    else out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 63)), out += (char)(0x80 | (c & 63));
}

constexpr struct { uint16_t code, letter; } kOthers[] = {
    {0x8140, 0x3000}, {0x8145, 0x30FB}, {0x8148, 0xFF1F}, {0x8149, 0xFF01}, {0x815B, 0x30FC}, {0x817E, 0x00D7}, {0x89A9, 0x9EC4}, {0x8D95, 0x9ED2}, {0x8EC0, 0x5B9F}, {0x9046, 0x8272}, {0x9048, 0x98DF}, {0x90B6, 0x751F}, {0x90C2, 0x9752}, {0x90D4, 0x8D64}, {0x91BA, 0x6751}, {0x95A8, 0x7269}, {0x96BC, 0x540D}};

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
        if (first < 0x80 || i + 1 == text.size()) {
            add(out, first < 0x80 ? first : '?');
            continue;
        }
        const uint32_t code = first << 8 | (unsigned char)text[++i];
        const auto* other = std::ranges::find(kOthers, code, [](const auto& o) { return o.code; });
        if (code >= 0x829F && code <= 0x82F1) add(out, code - 0x829F + 0x3041);
        else if (code >= 0x8340 && code <= 0x8396 && code != 0x837F) add(out, code - 0x8340 + 0x30A1 - (code > 0x837F));
        else if (code >= 0x824F && code <= 0x8279) add(out, code - 0x824F + 0xFF10 + (code >= 0x8260 ? 0xFF21 - 0xFF10 - 0x11 : 0));
        else add(out, other != std::end(kOthers) ? other->letter : '?');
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
