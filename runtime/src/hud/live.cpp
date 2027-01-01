// SPDX-License-Identifier: MPL-2.0
#include "live.h"

#include <algorithm>

#include "../gx/hash.h"
#include "game_memory.h"

namespace hud {

namespace {

constexpr int kEvery = 6, kStands = 20;  // steps between two looks; looks without a change until something stands still again
constexpr uint32_t kMostShapes = 8192, kMostTriangles = 20000;

constexpr uint64_t kMix = 0x9E3779B97F4A7C15u;

std::shared_ptr<Shape> read_shape(const Part& e) {
    constexpr uint32_t kEach = 84;
    const uint32_t many = (uint32_t)std::clamp<int32_t>((int16_t)e.half(0xD8), 0, (int32_t)kMostTriangles);
    const Part corners((uint32_t)e.word(0xDC), std::max(4u, many * kEach));
    auto shape = std::make_shared<Shape>();
    char name[48];
    text(name, (uint32_t)Part((uint32_t)e.word(8), 4).word(0));
    shape->name = name;
    if (!corners) return shape;
    shape->triangles.resize(many);
    for (uint32_t t = 0; t < many; t++) {
        Triangle& to = shape->triangles[t];
        for (uint32_t c = 0; c < 9; c++) to.at[c / 3][c % 3] = (float)ldf32(corners.at + t * kEach + 4 * c);
        for (const auto& c : to.at) shape->box.add(c);
    }
    return shape;
}

int flag_of(int32_t variable) { return variable >= -130000000 && variable < -120000000 ? variable + 130000000 : -1; }

void read_ways(std::vector<Live::Way>& to, const Addresses& from) {
    const auto rows = [&](Live::Way::Kind kind, uint32_t table, int32_t many, uint32_t size, uint32_t name, uint32_t shapes, uint32_t target, uint32_t on) {
        for (uint32_t i = 0; i < (uint32_t)std::clamp(many, 0, 32); i++) {
            const Part row(table + i * size, size);
            if (!row || !(on >> i & 1)) continue;
            const auto word = [&](uint32_t at) { char s[48]; return text(s, (uint32_t)row.word(at)), std::string(s); };
            to.push_back({kind, {word(shapes), word(shapes + 4)}, word(name), word(target), word(target + 4)});
        }
    };
    const Part doors = behind(from.doors, 0x57C), lifts = behind(from.lifts, 12);
    rows(Live::Way::Door, (uint32_t)doors.word(0x36C), doors.word(0x370), 0x20, 4, 0xC, 0x14, (uint32_t)doors.word(0x474));
    rows(Live::Way::Pipe, (uint32_t)doors.word(0x2DC), doors.word(0x2E0), 0x20, 8, 0x10, 0x18, (uint32_t)doors.word(0x364));
    rows(Live::Way::Lift, (uint32_t)lifts.word(8), lifts.word(4), 0x2C, 4, 0x14, 0x24, ~0u);  // of the last room that had some; the shapes say whether it is this one
}

void read_things(Live& room, const Addresses& from) {
    std::vector<Live::Thing>& to = room.things;
    const auto each = [](const Part& work, uint32_t count, uint32_t list, uint32_t size, auto&& take) {
        for (uint32_t i = 0; i < (uint32_t)std::clamp(work.word(count), 0, 1024); i++)
            if (const Part e((uint32_t)work.word(list) + i * size, size); e) take(e);
    };
    const auto put = [&](Live::Thing::Kind kind, const Part& e, uint32_t place, int flag = -1) { to.push_back({kind, {e.number(place), e.number(place + 4), e.number(place + 8)}, flag, {}, {}}); };

    std::unordered_map<std::string, int> keepers;
    each(behind(from.shops, 8), 4, 0, 20, [&](const Part& e) {
        char name[32], counter[48];
        text(name, (uint32_t)e.word(4)), text(counter, (uint32_t)e.word(12));
        if (name[0]) keepers[name] = e.word(0);
        else if (const Box b = room.box(counter); b.there()) room.things.push_back({Live::Thing::Keeper, {b.middle(0), b.low[1], b.middle(2)}, -1, {}, {}, e.word(0)});  // a shop for somebody tiny: nobody is seen
    });
    each(behind(from.people, 12), 4, 8, 0x748, [&](const Part& e) {
        // Enemies come from the room's setup file or from a template, and belong to a tribe. What another camera sees is laid over the picture.
        constexpr int32_t kRoomCamera = 5;
        if (!(e.word(8) & 1) || e.word(4) || e.word(0x348) || e.word(0x49C) || e.word(0x298) != kRoomCamera) return;
        const auto word = [&](uint32_t at) { const char* const t = (const char*)ppc_ptr(e.at + at); return std::string(t, strnlen(t, 32)); };
        const std::string name = word(0x24);
        const auto keeper = keepers.find(name);
        if (keeper == keepers.end() && e.word(8) & 0x40000000) return;
        put(keeper == keepers.end() ? Live::Thing::Person : Live::Thing::Keeper, e, 0x2A0);
        to.back().name = name, to.back().figure = word(0x48);
        if (keeper != keepers.end()) to.back().sort = keeper->second;
    });
    each(behind(from.objects, 8), 0, 4, 0x2A8, [&](const Part& e) {
        const uint32_t runs = (uint32_t)e.word(0x240);
        if (!(e.word(0) & 1) || e.word(0) & 0x4000 || !runs) return;
        if (runs == from.chest) {
            constexpr int32_t kOpen = 100;  // since the room was entered
            if (e.word(0x24C) != kOpen) put(Live::Thing::Chest, e, 0x18, flag_of(e.word(0x254)));
        }
        if (runs == from.save) put(Live::Thing::Save, e, 0x18);
        else if (const auto place = std::ranges::find(from.places, runs); place != std::end(from.places)) put(Live::Thing::Place, e, 0x18), to.back().sort = (int)(place - std::begin(from.places));
    });
    each(behind(from.items, 8), 0, 4, 0x88, [&](const Part& e) {
        if (const int flag = flag_of(e.word(0x2C)); e.word(0) & 1 && !(e.word(0) & 0x802) && flag >= 0) put(Live::Thing::Item, e, 0x14, flag);
    });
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

std::shared_ptr<const Live> LiveReader::read(const Addresses& from, const State& s) {
    if (!s.in_room() || s.sequence != kGame) return forget(), nullptr;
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
    for (uint32_t r = 0; r < std::min<uint32_t>((uint32_t)group.word(0), 2); r++) {
        const Part room(group.at + r * kRoom, kRoom);
        const uint32_t count = std::min((uint32_t)room.word(0x188), kMostShapes), list = (uint32_t)room.word(0x18C);
        for (uint32_t i = 0; i < count; i++) {
            const Part e(list + i * kSize, kSize);
            const uint32_t flags = e.half(0), attributes = (uint32_t)e.word(4);
            if (!e || flags & 0x80) continue;
            // The game works its corners out again only when its place (a matrix) is another: so they need not be looked at.
            const uint64_t place = (gx::hash64(ppc_ptr(e.at + 8), 0x34) ^ gx::hash64(ppc_ptr(e.at + 0xD8), 8)) * kMix;
            const bool on = !(flags & 1);
            Known& k = known_[e.at];
            const bool is_new = !k.shape, moved = !is_new && k.place != place;
            if (is_new || moved || k.shape->on != on || k.shape->attributes != attributes) {
                auto shape = moved || is_new ? read_shape(e) : std::make_shared<Shape>(*k.shape);
                shape->attributes = attributes, shape->on = on;
                k = {place, moved ? 0 : is_new ? kStands : k.still, std::move(shape)};
            } else if (k.still < kStands) {
                k.still++;
            }
            const auto above = index.find((uint32_t)e.word(0x104));
            now->parents.push_back(above == index.end() ? -1 : above->second);
            index.emplace(e.at, (int)now->shapes.size());
            const bool moves = k.still < kStands;
            if (!moves && (k.shape->counts(true) || k.shape->counts(false))) now->look = (now->look ^ place ^ attributes) * kMix + e.at;
            now->shapes.push_back(k.shape), now->moves.push_back(moves);
        }
    }
    read_ways(now->ways, from), read_things(*now, from);
    return last_ = now;
}

}  // namespace hud
