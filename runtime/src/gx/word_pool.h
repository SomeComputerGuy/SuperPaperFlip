// SPDX-License-Identifier: MPL-2.0
// Pieces of one growing array of 32-bit words that has a copy on the graphics chip.
#pragma once
#include <bit>
#include <cstdint>
#include <vector>

namespace gx {

class WordPool {
public:
    // The start of `words` words; what is there is left over from others.
    uint32_t take(uint32_t words) {
        const uint32_t c = size_class(words);
        std::vector<uint32_t>& f = free_[c];
        if (!f.empty()) {
            const uint32_t at = f.back();
            f.pop_back();
            return at;
        }
        const uint32_t at = uint32_t(data_.size());
        data_.resize(data_.size() + class_words(c));
        return at;
    }
    // It can still be in use by pictures that are not finished, so it is given away again only after kKeep frames.
    void give_back(uint32_t at, uint32_t words) { leaving_[frame_ % kKeep].push_back({at, size_class(words)}); }
    void next_frame() {
        ++frame_;
        for (const Leaving& l : leaving_[frame_ % kKeep]) free_[l.size_class].push_back(l.at);
        leaving_[frame_ % kKeep].clear();
    }

    uint32_t* at(uint32_t word) { return data_.data() + word; }  // until the next take()
    const std::vector<uint32_t>& data() const { return data_; }

    static constexpr uint32_t kKeep = 8;

private:
    // up to 256 words in steps of 4, then powers of two
    static uint32_t size_class(uint32_t words) { return words <= 256 ? (words + 3) / 4 : 64 + uint32_t(std::bit_width(words - 1)) - 8; }
    static uint32_t class_words(uint32_t c) { return c <= 64 ? c * 4 : 256u << (c - 64); }

    struct Leaving {
        uint32_t at;
        uint32_t size_class;
    };
    std::vector<uint32_t> data_;
    std::vector<uint32_t> free_[64 + 25];
    std::vector<Leaving> leaving_[kKeep];
    uint64_t frame_ = 0;
};

}  // namespace gx
