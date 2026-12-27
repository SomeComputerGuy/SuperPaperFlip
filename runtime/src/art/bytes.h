// A file of the game while it is read. Nothing in it is trusted: what lies outside reads as 0 and makes the file bad.
#pragma once
#include <bit>
#include <cstdint>
#include <string>
#include <vector>

namespace art {

inline uint64_t key_of(const void* data, size_t size) {  // FNV-1a
    uint64_t key = 0xCBF29CE484222325;
    for (size_t i = 0; i < size; i++) key = (key ^ ((const uint8_t*)data)[i]) * 0x100000001B3;
    return key;
}

class Bytes {
public:
    Bytes(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    explicit Bytes(const std::vector<uint8_t>& all) : Bytes(all.data(), all.size()) {}

    size_t size() const { return size_; }
    bool bad() const { return bad_; }
    bool has(uint64_t at, uint64_t count, uint64_t each = 1) const { return at <= size_ && count <= (size_ - at) / each; }

    // `count` things of `each` bytes at `at`; nullptr: they are not all there
    const uint8_t* range(uint64_t at, uint64_t count, uint64_t each = 1) const { return has(at, count, each) ? data_ + at : (bad_ = true, nullptr); }
    uint8_t u8(uint64_t at) const {
        const uint8_t* p = range(at, 1);
        return p ? *p : 0;
    }
    uint16_t u16(uint64_t at) const {
        const uint8_t* p = range(at, 2);
        return p ? (uint16_t)(p[0] << 8 | p[1]) : 0;
    }
    uint32_t u32(uint64_t at) const {
        const uint8_t* p = range(at, 4);
        return p ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3] : 0;
    }
    float f32(uint64_t at) const { return std::bit_cast<float>(u32(at)); }
    std::string name(uint64_t at, size_t most) const {
        std::string s;
        for (char c; s.size() < most && (c = (char)u8(at + s.size())); ) s += c;
        return s;
    }
    Bytes part(uint64_t at, uint64_t count) const {
        const uint8_t* p = range(at, count);
        return {p, p ? (size_t)count : 0};
    }

private:
    const uint8_t* data_;
    size_t size_;
    mutable bool bad_ = false;
};

}  // namespace art
