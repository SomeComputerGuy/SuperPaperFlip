// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace gfx::compile_journal {
enum Type : uint32_t { kModule = 1, kPipeline = 2, kFast = 3, kFastModule = 4 };  // kFast: one of the fast pipelines of gx_pipelines.cpp, kFastModule: a shader of those
size_t open(const std::string& dir, const std::string& key);  // returns how many of kFast and kFastModule are left out
bool left_out(Type type, uint64_t id);
struct Entry {
    uint32_t type, crashed;
    uint64_t id;
};
Entry compiles(const Entry& now);  // what this thread gives the driver, type 0: nothing; returns what it was before
struct Scope {
    Scope(Type type, uint64_t id) : before(compiles({type, 0, id})) {}
    ~Scope() { compiles(before); }
    const Entry before;
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};
inline uint64_t id_hash(const void* data, size_t size, uint64_t seed) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull ^ seed;
    for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h ? h : 1;
}
inline uint64_t module_id(const uint32_t* words, size_t bytes) { return id_hash(words, bytes, 0x6D6F64756C65ull); }
inline uint64_t pipeline_id(const uint64_t* modules, size_t count) {
    return id_hash(modules, count * sizeof(uint64_t), 0x7069706500ull);
}
}

extern "C" void superpaperflip_compile_journal_on_crash();
