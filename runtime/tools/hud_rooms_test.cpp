// SPDX-License-Identifier: MPL-2.0
// The shapes of a room from a file made here.
#include <bit>
#include <cmath>
#include <string>
#include <vector>

#include "hud/rooms.h"
#include "system_test.h"

namespace {

using namespace hud;

struct Writer {  // of big-endian words, with pointers to what comes later
    uint32_t base;
    std::vector<uint8_t> bytes;
    uint32_t at() const { return base + (uint32_t)bytes.size(); }
    uint32_t word(uint32_t v) {
        const uint32_t a = at();
        for (int i = 3; i >= 0; i--) bytes.push_back((uint8_t)(v >> 8 * i));
        return a;
    }
    void half(uint32_t v) { bytes.push_back((uint8_t)(v >> 8)), bytes.push_back((uint8_t)v); }
    void number(float v) { word(std::bit_cast<uint32_t>(v)); }
    void put(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) bytes[a - base + i] = (uint8_t)(v >> (24 - 8 * i)); }
    uint32_t text(const std::string& s) {
        const uint32_t a = at();
        bytes.insert(bytes.end(), s.begin(), s.end()), bytes.push_back(0);
        while (bytes.size() & 3) bytes.push_back(0);
        return a;
    }
};

std::vector<uint8_t> packed(const std::vector<uint8_t>& all) {  // LZ10 with nothing but single bytes
    std::vector<uint8_t> out = {0x10, (uint8_t)all.size(), (uint8_t)(all.size() >> 8), (uint8_t)(all.size() >> 16)};
    for (size_t i = 0; i < all.size(); i++) {
        if (i % 8 == 0) out.push_back(0);
        out.push_back(all[i]);
    }
    return out;
}

void shapes() {
    Writer d{0, {}};  // what the offsets of map.dat count from
    d.word(0);
    const uint32_t tree = d.text("A"), root = d.text("world"), ground = d.text("yuka"), other = d.text("S");
    const uint32_t mode = d.word(0x00020000);
    d.word(0), d.word(0x2000);
    const uint32_t vertices = d.at();
    d.word(vertices + 0x48);
    while (d.at() < vertices + 0x44) d.word(0);
    d.word(1), d.word(4);  // halves
    for (int v : {0, 0, 0, 20, 0, 0, 0, 20, 0, 20, 20, 0}) d.half((uint32_t)v);
    const uint32_t mesh = d.word(1);
    d.word(1), d.word(1), d.word(vertices);
    const uint32_t strip = d.at() + 8;
    d.word(strip), d.word(11);
    d.bytes.push_back(0x98), d.half(4);
    for (uint32_t i : {0u, 1u, 2u, 3u}) d.half(i);
    d.bytes.push_back(0);
    const auto joint = [&](uint32_t name, uint32_t child, uint32_t next, float x, uint32_t with) {
        const uint32_t a = d.at();
        for (uint32_t v : {name, 0u, 0u, child, next, 0u}) d.word(v);
        for (float v : {1.0f, 1.0f, 1.0f, 0.0f, 0.0f, x ? 90.0f : 0.0f, x, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}) d.number(v);
        d.word(mode), d.word(with ? 1 : 0), d.word(0), d.word(with);
        return a;
    };
    const uint32_t floor = joint(ground, 0, 0, 5, mesh), hits = joint(tree, floor, 0, 0, 0), drawn = joint(other, 0, hits, 0, mesh), top = joint(root, drawn, 0, 0, 0), info = d.at();
    for (uint32_t v : {tree, top, other, tree, 0u}) d.word(v);

    Writer f{0, {}};
    const uint32_t size = (uint32_t)d.bytes.size();
    for (uint32_t v : {0u, size, 0u, 1u, 0u, 0u, 0u, 0u}) f.word(v);
    f.bytes.insert(f.bytes.end(), d.bytes.begin(), d.bytes.end());
    f.word(info), f.word(0), f.text("information");

    Writer a{0, {}};
    const char* const names[] = {"", ".", "dvd", "map", "he1_01", "map.dat"};
    std::string all;
    a.word(0x55AA382D), a.word(0x20), a.word(0), a.word(0x100);
    for (int i = 0; i < 4; i++) a.word(0);
    for (uint32_t i = 0; i < 6; i++) a.word((i < 5 ? 1u << 24 : 0) | (uint32_t)all.size()), a.word(i < 5 ? 0 : 0x100), a.word(i < 5 ? 6 : (uint32_t)f.bytes.size()), all += names[i], all += '\0';
    a.bytes.insert(a.bytes.end(), all.begin(), all.end()), a.bytes.resize(0x100), a.bytes.insert(a.bytes.end(), f.bytes.begin(), f.bytes.end());

    std::string err;
    const auto read = [&](const char* name, const std::vector<uint8_t>& file) { return read_room(name, file, err); };
    const auto out = read("he1_01", packed(a.bytes));
    check(out && out->shapes.size() == 2 && out->shapes[1]->name == "yuka" && out->parents[1] == 0 && out->shapes[1]->attributes == 0x2000 && out->shapes[1]->on, "the shapes to run into, and only these " + err);
    if (!out || out->shapes.size() != 2 || out->shapes[1]->triangles.size() != 2) return check(false, "two triangles of a strip");
    const Shape& ground_shape = *out->shapes[1];
    const Triangle& one = ground_shape.triangles[0];
    const auto near = [](float x, float y) { return std::abs(x - y) < 0.01f; };
    check(near(one.at[0][0], 50) && near(one.at[2][0], 50) && near(one.at[2][1], 100) && near(one.at[1][0], -50) && near(one.at[1][1], 0), "turned, moved and in the player's measure");
    check(near(ground_shape.triangles[1].at[2][0], -50) && near(ground_shape.triangles[1].at[2][1], 100) && near(ground_shape.box.high[1], 100), "every second one the other way round");
    check(!read("he1_02", packed(a.bytes)) && !read("he1_01", {0x10, 1}), "a file of another room, a damaged one");
    size_t wrong = 0;
    for (size_t i = 0x100; i < a.bytes.size(); i++) {  // none of these may do more than fail
        std::vector<uint8_t> bad = a.bytes;
        bad[i] ^= 0xFF;
        wrong += !read("he1_01", packed(bad));
    }
    check(wrong, "damaged anywhere");
    const auto put = [&](uint32_t at, uint32_t v) { for (int i = 0; i < 4; i++) a.bytes[0x100 + 0x20 + at + i] = (uint8_t)(v >> (24 - 8 * i)); };
    const auto whole = a.bytes;
    put(mesh, 0), put(mesh + 8, 0), put(mesh + 0x10, strip), put(strip, 0xFFFFFFFF);
    check(!read("he1_01", packed(a.bytes)), "corners without any data, four thousand million of them");
    a.bytes = whole, put(mesh, 0), put(mesh + 8, 0x200), put(mesh + 0x10, strip), put(strip, 0x7FFFFFFF);
    check(!read("he1_01", packed(a.bytes)), "more corners than the file has room for");
    a.bytes = whole, put(mesh + 4, 0x7FFFFFFF);
    check(!read("he1_01", packed(a.bytes)), "more strips than that");
}

}  // namespace

void hud_rooms_tests() { shapes(); }
