// SPDX-License-Identifier: MPL-2.0
#include "gx/copies.h"

#include <algorithm>

#include "gx/frame.h"
#include "gx/hash.h"
#include "gx/texture_cache.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }
constexpr int kWidth = 640, kHeight = 528;  // of the picture memory
constexpr uint32_t kPhysical = 0x3FFFFFFF;

bool overlap(uint32_t a, uint32_t a_size, uint32_t b, uint32_t b_size) { return a < uint64_t(b) + b_size && b < uint64_t(a) + a_size; }

TextureFormat read_as(CopyShape::Kind k) {
    switch (k) {
    case CopyShape::R4: return TextureFormat::I4;
    case CopyShape::RA4: return TextureFormat::IA4;
    case CopyShape::RA8: case CopyShape::RG8: case CopyShape::GB8: return TextureFormat::IA8;
    case CopyShape::RGB565: return TextureFormat::RGB565;
    case CopyShape::RGB5A3: return TextureFormat::RGB5A3;
    case CopyShape::RGBA8: return TextureFormat::RGBA8;
    default: return TextureFormat::I8;
    }
}

}  // namespace

CopyShape::CopyShape(const Copy& c) {
    x = int(bits(c.source, 0, 10));
    y = int(bits(c.source, 10, 10));
    source_width = std::min(int(bits(c.size, 0, 10)) + 1, kWidth - x);
    source_height = std::min(int(bits(c.size, 10, 10)) + 1, kHeight - y);
    half = bits(c.control, 9, 1);
    width = uint32_t(source_width + half) >> half;
    height = uint32_t(source_height + half) >> half;
    address = (c.address << 5) & kPhysical;
    stride = bits(c.stride, 0, 10) << 5;
    const uint32_t k = bits(c.control, 4, 3) | bits(c.control, 3, 1) << 3;  // its highest bit is the lowest one of the register
    kind = Kind(k);
    format = read_as(kind);
    depth = bits(c.pixel_format, 0, 3) == 3;
    alpha = bits(c.pixel_format, 0, 3) == 1;
    luminance = bits(c.control, 15, 2) == 3;
    exists = source_width > 0 && source_height > 0 && stride && k <= GB8;
    if (!exists) return;
    const uint32_t block_height = format == TextureFormat::I4 ? 8 : 4;
    rows = (height + block_height - 1) / block_height;
    row_bytes = texture_level_bytes(format, width, block_height);
}

// Only its rows: what the game writes between them does not touch the copy.
uint64_t Copies::hash(const CopyShape& s) const {
    const uint8_t* const bytes = watch_.memory().at(s.address, s.size());
    if (s.stride <= s.row_bytes) return hash64(bytes, s.size());
    uint64_t sum = 0;
    for (uint32_t row = 0; row < s.rows; ++row) {
        const uint64_t both[2] = {sum, hash64(bytes + row * size_t(s.stride), s.row_bytes)};
        sum = hash64(both, sizeof both);
    }
    return sum;
}

uint32_t Copies::make_room(const CopyShape& s, std::vector<uint32_t>& gone) {
    ++version_;
    uint32_t number = kNone;
    for (auto i = made_.begin(); i != made_.end();) {
        const CopyShape& o = i->shape;
        // nothing of it is left: the new one has no gaps and covers it
        const bool covered = s.stride <= s.row_bytes && o.address >= s.address && uint64_t(o.address) + o.size() <= uint64_t(s.address) + s.size();
        const bool again = o.address == s.address && o.format == s.format && o.width == s.width && o.height == s.height && o.stride == s.stride;
        if (!covered && !again) {
            i->partial |= overlap(s.address, s.size(), o.address, o.size());
            ++i;
            continue;
        }
        if (again && textures_.owners(i->number) == 1) number = i->number;
        else textures_.release(i->number, gone);
        i = made_.erase(i);
    }
    return number;
}

uint32_t Copies::add(const Copy& copy, std::vector<uint32_t>& gone) {
    const CopyShape s(copy);
    if (!s.exists || !watch_.memory().at(s.address, s.size())) return kNone;
    uint32_t number = make_room(s, gone);
    if (number == kNone) number = textures_.take_number();
    else textures_.forget_twin(number);  // the picture will be another one
    made_.push_back({s, number, frame_, frame_, hash(s)});
    publish();
    return number;
}

bool Copies::again_at(uint32_t to, uint32_t from, uint32_t size, std::vector<uint32_t>& gone) {
    to &= kPhysical, from &= kPhysical;
    if (overlap(to, size, from, size) || !watch_.memory().at(to, size)) return false;
    drop_changed(from, size, gone);
    const auto i = std::find_if(made_.begin(), made_.end(), [&](const Made& m) { return m.shape.address == from; });
    if (i == made_.end() || i->written || i->partial || i->shape.size() != size || i->shape.stride != i->shape.row_bytes) return false;
    Made m = *i;
    textures_.share(m.number);
    m.shape.address = to, m.used = frame_, m.look = false;
    if (const uint32_t before = make_room(m.shape, gone); before != kNone) textures_.release(before, gone);
    m.memory = hash(m.shape);
    made_.push_back(m);
    publish();
    return true;
}

void Copies::drop_changed(uint32_t address, uint32_t size, std::vector<uint32_t>& gone) {
    const size_t before = made_.size();
    for (auto i = made_.begin(); i != made_.end();) {
        if (i->look && overlap(address, size, i->shape.address, i->shape.size())) {
            i->look = false;
            if (hash(i->shape) != i->memory) {
                textures_.release(i->number, gone);
                i = made_.erase(i);
                continue;
            }
        }
        ++i;
    }
    if (made_.size() == before) return;
    ++version_;
    publish();
}

uint32_t Copies::find(uint32_t address, uint32_t size, TextureFormat format, uint32_t width, uint32_t height, uint32_t levels, std::vector<uint32_t>& gone) {
    address &= kPhysical;
    if (made_.empty()) return kNone;
    drop_changed(address, size, gone);
    // the newest one that has any of these bytes
    for (size_t i = made_.size(); i-- > 0;) {
        Made& m = made_[i];
        const CopyShape& s = m.shape;
        if (!overlap(address, size, s.address, s.size())) continue;
        m.used = frame_;
        const bool same = s.address == address && s.format == format && s.width == width && s.height == height && levels == 1 && s.stride == s.row_bytes && !m.partial;
        return same ? m.number : kNone;
    }
    return kNone;
}

std::vector<Copies::Made> Copies::needed(uint32_t address, uint32_t size, std::vector<uint32_t>& gone) {
    address &= kPhysical;
    std::vector<Made> found;
    if (made_.empty()) return found;
    drop_changed(address, size, gone);
    for (Made& m : made_) {
        if (!overlap(address, size, m.shape.address, m.shape.size())) continue;
        m.used = frame_;  // somebody takes its bytes, for example to texture memory in each frame
        if (!m.written) found.push_back(m);
    }
    if (found.empty()) return found;
    // Writing one changes the memory of others that share its range: what the game wrote there has to be known before,
    // and bytes that a later copy has already put there must not be covered by an older one.
    for (size_t before = 0; before != found.size();) {
        before = found.size();
        for (const Made& f : std::vector<Made>(found)) drop_changed(f.shape.address, f.shape.size(), gone);
        std::vector<Made> more;
        for (Made& m : made_)
            if (std::any_of(found.begin(), found.end(), [&](const Made& f) { return overlap(f.shape.address, f.shape.size(), m.shape.address, m.shape.size()); })) more.push_back(m);
        found = std::move(more);
    }
    // the caller may end the frame before it writes them: none may be too old then
    for (Made& m : made_)
        if (std::any_of(found.begin(), found.end(), [&](const Made& f) { return f.is(m); })) m.used = frame_;
    return found;
}

void Copies::written(const std::vector<Made>& copies) {
    ++version_;
    for (Made& m : made_) {
        const bool now = std::any_of(copies.begin(), copies.end(), [&](const Made& c) { return c.is(m); });
        if (!now) continue;
        m.written = true;
        m.look = false;
        m.used = frame_;
        m.memory = hash(m.shape);
    }
    publish();
}

void Copies::look_again(uint32_t address, uint32_t size) {
    address &= kPhysical;
    for (Made& m : made_) {
        if (m.look || !overlap(address, size, m.shape.address, m.shape.size())) continue;
        m.look = true;
        ++version_;
    }
}

std::vector<Copies::Made> Copies::next_frame() {
    ++frame_;
    std::vector<Made> old;
    for (Made& m : made_) {
        m.look = true;  // writes that nobody has announced are found once per frame
        if (frame_ - m.used > kKeepFrames) old.push_back(m);
    }
    if (!made_.empty()) ++version_;
    return old;
}

void Copies::drop(const std::vector<Made>& copies, std::vector<uint32_t>& gone) {
    for (const Made& c : copies) {
        const auto i = std::find_if(made_.begin(), made_.end(), [&](const Made& m) { return m.is(c); });
        if (i == made_.end()) continue;
        textures_.release(i->number, gone);
        made_.erase(i);
    }
    ++version_;
    publish();
}

void Copies::drop_all(std::vector<uint32_t>& gone) {
    for (const Made& m : made_) textures_.release(m.number, gone);
    made_.clear();
    ++version_;
    publish();
}

void Copies::publish() {
    std::lock_guard lock(mutex_);
    waiting_.clear();
    for (const Made& m : made_)
        if (!m.written) waiting_.push_back({m.shape.address, m.shape.size()});
    waiting_count_.store(uint32_t(waiting_.size()), std::memory_order_release);
}

bool Copies::waiting(uint32_t address, uint32_t size) const {
    if (!waiting_count_.load(std::memory_order_acquire)) return false;
    address &= kPhysical;
    std::lock_guard lock(mutex_);
    return std::any_of(waiting_.begin(), waiting_.end(), [&](const Range& r) { return overlap(address, size, r.address, r.size); });
}

}  // namespace gx
