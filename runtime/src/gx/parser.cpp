// SPDX-License-Identifier: MPL-2.0
#include "gx/parser.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace gx {
namespace {

enum : uint8_t {
    kNop = 0x00,
    kLoadCp = 0x08,
    kLoadXf = 0x10,
    kLoadXfIndexed = 0x20,  // 0x20, 0x28, 0x30, 0x38: from arrays 12 to 15
    kCallList = 0x40,
    kMetrics = 0x44,
    kInvalidateVertices = 0x48,
    kLoadBp = 0x61,
    kDraw = 0x80,  // 0x80..0xBF: five bits primitive, three bits vertex format
};

uint32_t be16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return be16(p) << 16 | be16(p + 2); }

}  // namespace

// With `have` bytes at p (at least one): how many are needed. After an error: {0, false}.
Parser::Size Parser::command_size(const uint8_t* p, size_t have) {
    const uint8_t op = p[0];
    switch (op) {
    case kNop: case kMetrics: case kInvalidateVertices: case kKeepRegisters: case kRestoreRegisters: case kSceneDrawn: case kAside: case kAsideOver: return {1, true};
    case kLoadBp: case kLoadXfIndexed: case kLoadXfIndexed + 8: case kLoadXfIndexed + 16: case kLoadXfIndexed + 24: return {5, true};
    case kLoadCp: return {6, true};
    case kAgain: return have < 2 ? Size{2, false} : Size{2 + size_t(p[1]), true};
    case kCallList: return {9, true};
    case kLoadXf:
        if (have < 3) return {3, false};
        return {5 + 4 * size_t((p[2] & 15) + 1), true};
    default: break;
    }
    if ((op & 0xC0) != kDraw) {
        fail(p, "unknown command 0x%02X", op);
        return {0, false};
    }
    if (have < 3) return {3, false};
    const int each = registers_.vertex_size(op & 7);
    if (each < 0) {
        fail(p, "draw command 0x%02X: vertex format %u (0x%08X 0x%08X 0x%08X, parts 0x%08X 0x%08X) has a number of unknown kind", op, op & 7u,
             registers_.cp(cp::kFormatA + (op & 7)), registers_.cp(cp::kFormatB + (op & 7)), registers_.cp(cp::kFormatC + (op & 7)),
             registers_.cp(cp::kVertexParts0), registers_.cp(cp::kVertexParts1));
        return {0, false};
    }
    return {3 + size_t(be16(p + 1)) * size_t(each), true};
}

bool Parser::feed(const uint8_t* data, size_t size) {
    if (!error_.empty()) return false;
    // the command that the last piece ended in, with only the bytes it needs
    while (!partial_.empty() && size) {
        const Size need = command_size(partial_.data(), partial_.size());
        if (!error_.empty()) return false;
        const size_t take = std::min(need.bytes - partial_.size(), size);
        partial_.insert(partial_.end(), data, data + take);
        data += take;
        size -= take;
        if (partial_.size() < need.bytes) return true;
        if (!need.whole) {
            // the first bytes may have been all of it (a draw without vertices)
            const Size now = command_size(partial_.data(), partial_.size());
            if (!error_.empty()) return false;
            if (now.bytes > partial_.size()) continue;
        }
        command_end_ = position_ + partial_.size();
        carry_out(partial_.data());
        if (!error_.empty()) return false;
        position_ = command_end_;
        partial_.clear();
    }
    const size_t used = run(data, size);
    if (!error_.empty()) return false;
    partial_.insert(partial_.end(), data + used, data + size);
    return true;
}

// Carries out the whole commands in these bytes; returns how many bytes they were.
size_t Parser::run(const uint8_t* const p, const size_t size) {
    const uint64_t start = position_;
    size_t at = 0;
    // Most commands only set a register: these need neither the position nor another look at their first byte.
    while (at < size) {
        const uint8_t* const c = p + at;
        const size_t have = size - at;
        if (c[0] == kLoadBp) {
            if (have < 5) break;
            if (!bp::is_action(c[1])) {
                ++counts_.bp;
                registers_.write_bp(c[1], be32(c + 1) & 0xFFFFFF);
                at += 5;
                continue;
            }
        } else if (c[0] == kLoadXf) {
            if (have < 3) break;
            const uint32_t count = (c[2] & 15) + 1;
            if (have < 5 + 4 * count) break;
            load_xf(be16(c + 3), c + 5, count);
            at += 5 + 4 * count;
            continue;
        } else if (c[0] == kLoadCp) {
            if (have < 6) break;
            ++counts_.cp;
            registers_.write_cp(c[1], be32(c + 2));
            at += 6;
            continue;
        } else if (c[0] == kNop) {
            ++at;
            continue;
        }
        if (!list_) position_ = start + at;
        const Size need = command_size(c, have);
        if (!error_.empty() || !need.whole || need.bytes > have) break;
        if (!list_) command_end_ = position_ + need.bytes;
        carry_out(c);
        if (!error_.empty()) break;
        at += need.bytes;
    }
    if (!list_) position_ = start + at;
    return at;
}

void Parser::load_xf(uint32_t to, const uint8_t* data, uint32_t count) {
    ++counts_.xf;
    uint32_t words[16];
    for (uint32_t i = 0; i < count; ++i) words[i] = be32(data + 4 * i);
    registers_.write_xf(to, words, count);
}

void Parser::carry_out(const uint8_t* p) {
    const uint8_t op = p[0];
    switch (op) {
    case kNop: case kMetrics: case kAgain: return;
    case kInvalidateVertices: output_.vertex_cache_invalidated(); return;
    case kSceneDrawn: output_.scene_drawn(); return;
    case kAside: before_ = registers_, output_.aside(true); return;
    case kAsideOver: registers_.load(before_), added_ = false, output_.aside(false); return;
    case kKeepRegisters: kept_ = registers_, added_ = true; return;
    case kRestoreRegisters:
        if (added_) registers_.load(kept_);
        added_ = false;
        return;
    case kLoadBp: {
        ++counts_.bp;
        const uint32_t value = registers_.write_bp(p[1], be32(p + 1) & 0xFFFFFF);
        if (!bp::is_action(p[1])) return;
        output_.action(registers_, p[1], value, command_end_);
        if (!output_.failure().empty()) fail(p, "%s", output_.failure().c_str());
        return;
    }
    case kLoadCp:
        ++counts_.cp;
        registers_.write_cp(p[1], be32(p + 2));
        return;
    case kLoadXf: return load_xf(be16(p + 3), p + 5, (p[2] & 15) + 1);
    case kLoadXfIndexed: case kLoadXfIndexed + 8: case kLoadXfIndexed + 16: case kLoadXfIndexed + 24: {
        const unsigned array = 12 + (op - kLoadXfIndexed) / 8;
        const uint32_t index = be16(p + 1), count = (p[3] >> 4) + 1, to = be16(p + 3) & 0xFFF;
        const uint32_t from = registers_.cp(cp::kArrayBase + array) + (registers_.cp(cp::kArrayStride + array) & 0xFF) * index;
        const uint8_t* data = memory_.at(from, 4 * count);
        if (!data) return fail(p, "matrix load from array %u, entry %u: 0x%08X is not in memory", array, index, from);
        return load_xf(to, data, count);
    }
    case kCallList: return call_list(p);
    default: break;
    }
    Draw d;
    d.primitive = Primitive(op >> 3 & 7);
    d.format = op & 7;
    d.count = uint16_t(be16(p + 1));
    d.vertex_size = uint32_t(registers_.vertex_size(d.format));
    d.vertices = p + 3;
    d.list = list_;
    d.list_offset = list_ ? uint32_t(p - list_->data) : 0;
    d.added = added_;
    ++counts_.draws;
    counts_.vertices += d.count;
    output_.draw(registers_, d);
    if (!output_.failure().empty()) fail(p, "%s", output_.failure().c_str());
}

void Parser::call_list(const uint8_t* p) {
    if (list_) return fail(p, "display list called from a display list");
    List list{be32(p + 1), be32(p + 5), nullptr};
    list.data = memory_.at(list.address, list.size);
    if (!list.data) return fail(p, "display list 0x%08X of %u bytes is not in memory", list.address, list.size);
    ++counts_.lists;
    list_ = &list;
    output_.list_begin(registers_, list);
    const size_t used = run(list.data, list.size);
    if (error_.empty() && used != list.size) fail(list.data + used, "display list ends inside command 0x%02X", list.data[used]);
    if (error_.empty()) output_.list_end(registers_, list);
    list_ = nullptr;
}

void Parser::fail(const uint8_t* command, const char* format, ...) {
    char what[256], where[128];
    va_list a;
    va_start(a, format);
    vsnprintf(what, sizeof what, format, a);
    va_end(a);
    if (list_) snprintf(where, sizeof where, " (byte %llu of the stream, byte %zu of display list 0x%08X, %u bytes)", (unsigned long long)position_, size_t(command - list_->data), list_->address, list_->size);
    else snprintf(where, sizeof where, " (byte %llu of the stream)", (unsigned long long)position_);
    error_ = std::string("graphics commands: ") + what + where;
}

}  // namespace gx
