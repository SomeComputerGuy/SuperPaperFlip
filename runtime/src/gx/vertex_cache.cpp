// SPDX-License-Identifier: MPL-2.0
#include "gx/vertex_cache.h"

#include <algorithm>
#include <cstring>

namespace gx {

void VertexCache::put_in_table(uint32_t entry) {
    const Entry& e = entries_[entry];
    size_t at = mix(e.reader_key, e.address, e.source) & (table_.size() - 1);
    while (table_[at] != kNone) at = (at + 1) & (table_.size() - 1);
    table_[at] = entry;
}

void VertexCache::rebuild_table(size_t size) {
    table_.assign(size, kNone);
    for (uint32_t i = 0; i < entries_.size(); ++i) put_in_table(i);
}

// Decodes to scratch_ and notes which memory that depends on.
int VertexCache::read(Entry& e, const VertexReader& reader, const Draw& draw, std::string& why) {
    const uint32_t room = e.source * reader.words;
    if (scratch_.size() < room) scratch_.resize(room);
    for (;;) {
        const int count = decode_vertices(reader, watch_.memory(), draw.vertices, e.source, scratch_.data(), used_, why);
        if (count < 0) return -1;
        e.ranges = 0;
        e.range[e.ranges++] = watch_.range(e.address, e.source * reader.in_size);
        for (const ArrayUse& u : used_) {
            if (u.size) e.range[e.ranges++] = watch_.range(u.address, u.size);
        }
        const uint64_t before = watch_.bytes_hashed();
        for (uint32_t i = 0; i < e.ranges; ++i) watch_.changed(e.range[i]);
        e.seen = watch_.now();
        // If a block was hashed only now, the game could have changed it since it was decoded, and nobody would
        // notice later. So the vertices have to be read after the hash.
        if (watch_.bytes_hashed() == before) return count;
    }
}

void VertexCache::keep(Entry& e, const VertexReader& reader, std::vector<Words>& fresh) {
    e.first_word = pool_.take(e.taken);
    e.box = {};
    const uint32_t words = e.count * reader.words;
    if (!words) return;
    float low[3], high[3];
    for (uint32_t at = layout_offset(reader.layout, part::kPosition); at < words; at += reader.words) {
        float p[3];
        std::memcpy(p, &scratch_[at], sizeof p);
        for (int i = 0; i < 3; ++i) {
            low[i] = at < reader.words ? p[i] : std::min(low[i], p[i]);
            high[i] = at < reader.words ? p[i] : std::max(high[i], p[i]);
        }
    }
    for (int i = 0; i < 3; ++i) e.box.middle[i] = (low[i] + high[i]) / 2, e.box.reach[i] = (high[i] - low[i]) / 2;
    std::memcpy(pool_.at(e.first_word), scratch_.data(), words * sizeof(uint32_t));
    fresh.push_back({e.first_word, words});
}

VertexCache::Vertices VertexCache::find(const VertexReader& reader, const Draw& draw, std::vector<Words>& fresh, std::string& why) {
    const uint32_t address = (draw.list->address & 0x3FFFFFFF) + draw.list_offset + 3, source = draw.count;
    auto is = [&](const Entry& e) { return e.address == address && e.source == source && e.reader_key == reader.key; };
    uint32_t n = kNone;
    // most lists are drawn in the order of the frame before
    if (last_ + 1 < entries_.size() && is(entries_[last_ + 1])) {
        n = last_ + 1;
    } else {
        for (size_t at = mix(reader.key, address, source) & (table_.size() - 1); table_[at] != kNone; at = (at + 1) & (table_.size() - 1)) {
            if (is(entries_[table_[at]])) {
                n = table_[at];
                break;
            }
        }
    }

    if (n != kNone) {
        Entry& e = entries_[n];
        last_ = n;
        e.uses = e.frame == frame_ ? e.uses + 1 : 0;
        e.frame = frame_;
        uint64_t change = 0;
        for (uint32_t i = 0; i < e.ranges; ++i) change = std::max(change, watch_.changed(e.range[i]));
        if (change <= e.seen) {
            ++stats_.hits;
            return {e.first_word, e.count, e.uses, e.box};
        }
        const int count = read(e, reader, draw, why);
        if (count < 0) {
            e.seen = 0;  // not right for anyone
            return {0, -1, 0, {}};
        }
        const uint32_t words = uint32_t(count) * reader.words;
        if (count == e.count && (!words || !std::memcmp(pool_.at(e.first_word), scratch_.data(), words * sizeof(uint32_t)))) {
            ++stats_.hits;
            ++stats_.looked_again;
        } else {
            // pictures that are being drawn may still need the old ones
            ++stats_.changed;
            pool_.give_back(e.first_word, e.taken);
            e.count = uint16_t(count);
            keep(e, reader, fresh);
        }
        return {e.first_word, count, e.uses, e.box};
    }

    Entry e{};
    e.reader_key = reader.key;
    e.address = address;
    e.source = source;
    e.frame = frame_;
    const int count = read(e, reader, draw, why);
    if (count < 0) return {0, -1, 0, {}};
    e.taken = source * reader.words;
    e.count = uint16_t(count);
    keep(e, reader, fresh);
    ++stats_.added;
    last_ = uint32_t(entries_.size());
    entries_.push_back(e);
    if (entries_.size() * 2 > table_.size()) rebuild_table(table_.size() * 2);
    else put_in_table(last_);
    return {e.first_word, count, 0, e.box};
}

void VertexCache::remove_old(uint32_t age) {
    size_t kept = 0;
    for (const Entry& e : entries_) {
        if (frame_ - e.frame > age) pool_.give_back(e.first_word, e.taken);
        else entries_[kept++] = e;
    }
    if (kept == entries_.size()) return;
    entries_.resize(kept);
    rebuild_table(table_.size());
}

void VertexCache::next_frame() {
    pool_.next_frame();
    last_ = kNone;
    ++frame_;
    if (entries_.size() > kMany) remove_old(2);
    else if (frame_ % 64 == 0) remove_old(kKeepFrames);
}

}  // namespace gx
