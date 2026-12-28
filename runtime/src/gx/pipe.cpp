// SPDX-License-Identifier: MPL-2.0
#include "gx/pipe.h"

#include <algorithm>
#include <cstring>

namespace gx {

void Pipe::write(const uint8_t* data, size_t size) {
    if (state_.held) {
        const size_t n = std::min(size, sizeof state_.line - state_.held);
        std::memcpy(state_.line + state_.held, data, n);
        state_.held += n, data += n, size -= n;
        if (state_.held < sizeof state_.line) return;
        send(state_.line, sizeof state_.line);
    }
    state_.held = size % sizeof state_.line;
    if (size > state_.held) send(data, size - state_.held);
    std::memcpy(state_.line, data + size - state_.held, state_.held);
}

void Pipe::send(const uint8_t* data, size_t size) {
    if (state_.linked) commands_(data, size);
    for (; size; data += sizeof state_.line, size -= sizeof state_.line) {
        if (!state_.linked) std::memcpy(memory_ + state_.position, data, sizeof state_.line);
        if (state_.position == state_.end) state_.position = state_.base, state_.wrapped = true;
        else state_.position += sizeof state_.line;
    }
}

}  // namespace gx
