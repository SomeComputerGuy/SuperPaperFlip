// SPDX-License-Identifier: MPL-2.0
// Shared by the parts of gx_test.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1); \
        } \
    } while (0)

using Bytes = std::vector<uint8_t>;

struct Stream : Bytes {
    Stream& u8(uint32_t v) { push_back(uint8_t(v)); return *this; }
    Stream& u16(uint32_t v) { return u8(v >> 8).u8(v); }
    Stream& u32(uint32_t v) { return u16(v >> 16).u16(v); }
    Stream& bp(uint8_t reg, uint32_t v) { return u8(0x61).u32(uint32_t(reg) << 24 | (v & 0xFFFFFF)); }
    Stream& cp(uint8_t reg, uint32_t v) { return u8(0x08).u8(reg).u32(v); }
    Stream& xf(uint32_t address, const std::vector<uint32_t>& v) {
        u8(0x10).u16(uint32_t(v.size() - 1)).u16(address);
        for (uint32_t w : v) u32(w);
        return *this;
    }
    Stream& xf_indexed(int which, uint32_t index, uint32_t address, uint32_t count) { return u8(0x20 + 8 * which).u16(index).u16((count - 1) << 12 | address); }
    Stream& call(uint32_t address, uint32_t size) { return u8(0x40).u32(address).u32(size); }
    Stream& draw(uint8_t op, uint32_t count, uint32_t bytes) {
        u8(op).u16(count);
        for (uint32_t i = 0; i < bytes; ++i) u8(i * 7 + op);
        return *this;
    }
};

// gx_frame_test.cpp
void test_memory_watch();
void test_vertices();
void test_vertex_cache();
void test_frames();
void test_lists_beside_the_picture();
void test_textures_beside_the_picture();
void test_frames_from_ring();
void test_written_memory();
void test_damaged_frames();
void test_bounding_box();
void test_moves();
void test_copies();

// gx_layer_test.cpp
void test_layers();

// gx_texture_test.cpp
void test_texture_formats();
void test_texture_names();
void test_texture_cache();
void test_empty_cells();
