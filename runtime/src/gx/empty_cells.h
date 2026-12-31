// SPDX-License-Identifier: MPL-2.0
// Large pictures that are mostly empty. Games paint a background as several layers as large as the screen, most of
// them with little on them; the graphics chip would look at every pixel of each and throw most away. This finds the
// parts of the screen where such a draw can show something. The same triangles drawn only there make the same picture.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

#include "gx/frame.h"
#include "gx/wide.h"

namespace gx {

// Which cells of a texture have only texels with alpha 0.
struct EmptyCells {
    static constexpr uint32_t kColumns = 32, kRows = 32;
    uint32_t width = 0, height = 0;    // of the texture, 0: nothing is known
    uint32_t empty[kRows]{};           // a bit for each column

    // texels as in Frame::texels; stays unknown if nothing is empty or it is too small to matter
    // `around`: a cell with a drawn texel beside it isn't empty either
    static EmptyCells of(const uint32_t* texels, uint32_t width, uint32_t height, bool around = false);
};

struct ScreenPart {
    int x0, y0, x1, y1;  // pixels of the game, x1 and y1 behind the last one
};

// The parts of `inside` where the draw call may change something, without overlaps, as it is `placed`. False: draw it as it is.
bool filled_parts(const Frame& frame, const DrawCall& draw, const Pipeline& pipeline, const std::vector<uint32_t>& cached, const EmptyCells& cells, uint32_t texture_slot,
                  const Placement& placed, const ScreenPart& inside, std::vector<ScreenPart>& parts);

// For tests: does a texel with alpha 0 leave everything as it is, whatever its colour?
bool empty_is_invisible(const Pipeline& pipeline, const State& state, uint32_t texture_slot);

}  // namespace gx
