// SPDX-License-Identifier: MPL-2.0
#include "live.h"

#include <algorithm>

#include "../gx/hash.h"
#include "game_memory.h"

namespace hud {

namespace {

constexpr int kEvery = 6, kStands = 20;  // steps between two looks; looks without a change until something stands still again
constexpr uint32_t kMostShapes = 8192, kMostTriangles = 20000;

void beings(std::vector<Live::Being>& to, const Part& work, uint32_t count, uint32_t list, uint32_t size, uint32_t flags, uint32_t hidden, uint32_t name, uint32_t length, uint32_t place) {
    const uint32_t many = (uint32_t)std::clamp(work.word(count), 0, 1024), from = (uint32_t)work.word(list);
    for (uint32_t i = 0; i < many; i++) {
        const Part e(from + i * size, size);
        if (!(e.word(flags) & 1)) continue;
        const char* const text = (const char*)ppc_ptr(e.at + name);
        to.push_back({std::string(text, strnlen(text, length)), {e.number(place), e.number(place + 4), e.number(place + 8)}, (e.word(flags) & (int32_t)hidden) != 0});
    }
}

}  // namespace

void Box::add(const float* p) {
    const bool first = !there();
    for (int i = 0; i < 3; i++) low[i] = first ? p[i] : std::min(low[i], p[i]), high[i] = first ? p[i] : std::max(high[i], p[i]);
}

Box Live::box(const std::string& shape) const {
    Box b;
    std::vector<bool> in(shapes.size());
    bool found = false;
    for (size_t i = 0; i < shapes.size() && !shape.empty(); i++) {
        const Shape& s = *shapes[i];
        in[i] = (!found && s.name == shape) || (parents[i] >= 0 && in[(size_t)parents[i]]);
        found |= in[i];
        if (!in[i] || !s.box.there()) continue;
        b.add(s.box.low), b.add(s.box.high);
    }
    return b;
}

const Live::Being* Live::find(const std::vector<Being>& all, const std::string& name) const {
    const auto at = std::ranges::find(all, name, &Being::name);
    return at == all.end() || name.empty() ? nullptr : &*at;
}

std::shared_ptr<const Live> LiveReader::read(const Addresses& from, const State& s) {
    if (!s.in_room() || s.sequence != kGame) return known_.clear(), wait_ = 0, last_ = nullptr;
    const bool fresh = !last_ || strcmp(last_->room, s.room) != 0;
    if (!fresh && wait_-- > 0) return last_;
    wait_ = kEvery - 1;
    if (fresh) known_.clear();

    auto now = std::make_shared<Live>();
    memcpy(now->room, s.room, sizeof now->room);
    constexpr uint32_t kGroup = 0x34C, kActive = 0x698, kRoom = 0x1A4, kSize = 0x114;
    const Part work = behind(from.shapes, kActive + 4);
    const Part group(work ? work.at + ((uint32_t)work.word(kActive) & 1) * kGroup : 0, kGroup);
    std::unordered_map<uint32_t, int> index;
    bool changed = fresh;
    for (uint32_t r = 0; r < std::min<uint32_t>((uint32_t)group.word(0), 2); r++) {
        const Part room(group.at + r * kRoom, kRoom);
        const uint32_t count = std::min((uint32_t)room.word(0x188), kMostShapes), list = (uint32_t)room.word(0x18C);
        for (uint32_t i = 0; i < count; i++) {
            const Part e(list + i * kSize, kSize);
            const uint32_t flags = e.half(0), many = (uint32_t)std::clamp<int32_t>((int16_t)e.half(0xD8), 0, (int32_t)kMostTriangles);
            constexpr uint32_t kEach = 84;
            const Part corners((uint32_t)e.word(0xDC), std::max(4u, many * kEach));
            if (!e || flags & 0x80) continue;
            uint64_t hash = many;
            for (uint32_t t = 0; t < many && corners; t++) hash = (hash ^ gx::hash64(ppc_ptr(corners.at + t * kEach), 36)) * 0x9E3779B97F4A7C15u;
            const uint32_t attributes = (uint32_t)e.word(4);
            const bool on = !(flags & 1);
            Known& k = known_[e.at];
            const bool is_new = !k.shape, moved = !is_new && k.corners != hash, stood = k.still == kStands;
            const auto counts = [&] { return k.shape->counts(true) || k.shape->counts(false); };
            if (is_new || moved || k.shape->on != on || k.shape->attributes != attributes) {
                // One that starts to move leaves the map; one that is switched is another at once.
                changed |= !is_new && (!moved || stood) && counts();
                auto shape = std::make_shared<Shape>();
                char name[48];
                text(name, (uint32_t)Part((uint32_t)e.word(8), 4).word(0));
                shape->name = name, shape->attributes = attributes, shape->on = on;
                for (uint32_t t = 0; t < many && corners; t++) {
                    Triangle& to = shape->triangles.emplace_back();
                    for (uint32_t c = 0; c < 9; c++) to.at[c / 3][c % 3] = (float)ldf32(corners.at + t * kEach + 4 * c);
                    for (const auto& c : to.at) shape->box.add(c);
                }
                k = {hash, moved ? 0 : is_new ? kStands : k.still, std::move(shape)};
                changed |= !moved && counts();
            } else if (!stood) {
                changed |= ++k.still == kStands && counts();
            }
            const auto above = index.find((uint32_t)e.word(0x104));
            now->parents.push_back(above == index.end() ? -1 : above->second);
            index.emplace(e.at, (int)now->shapes.size());
            now->shapes.push_back(k.shape), now->moves.push_back(k.still < kStands);
        }
    }
    changed |= last_ && last_->shapes.size() != now->shapes.size();
    now->look = changed ? ++look_ : look_;
    beings(now->people, behind(from.people, 12), 4, 8, 0x748, 8, 0x40000000, 0x24, 32, 0x2A0);
    beings(now->objects, behind(from.objects, 8), 0, 4, 0x2A8, 0, 0x4000, 8, 16, 0x18);
    beings(now->items, behind(from.items, 8), 0, 4, 0x88, 0, 0x802, 4, 12, 0x14);
    return last_ = now;
}

}  // namespace hud
