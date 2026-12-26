// SPDX-License-Identifier: MPL-2.0
#include "gx/pipe.h"

#include <algorithm>
#include <cstring>

namespace gx {

void Pipe::write(const uint8_t* data, size_t size) {
    if (held_) {
        const size_t n = std::min(size, sizeof line_ - held_);
        std::memcpy(line_ + held_, data, n);
        held_ += n, data += n, size -= n;
        if (held_ < sizeof line_) return;
        send(line_, sizeof line_);
    }
    held_ = size % sizeof line_;
    if (size > held_) send(data, size - held_);
    std::memcpy(line_, data + size - held_, held_);
}

void Pipe::send(const uint8_t* data, size_t size) {
    if (linked_) commands_(data, size);
    for (; size; data += sizeof line_, size -= sizeof line_) {
        if (!linked_) std::memcpy(memory_ + position_, data, sizeof line_);
        if (position_ == end_) position_ = base_, wrapped_ = true;
        else position_ += sizeof line_;
    }
}

}  // namespace gx
