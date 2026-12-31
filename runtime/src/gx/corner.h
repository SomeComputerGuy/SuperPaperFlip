// SPDX-License-Identifier: MPL-2.0
// Where a vertex of a frame comes to lie, as gx.vert does it.
#pragma once
#include <vector>

#include "gx/frame.h"

namespace gx {

struct Corner {
    double x, y, s, t;  // on the screen in pixels of the game, in the texture in texels
};
// For coordinates that are a matrix times a position or a coordinate of the vertex; without a texture if `coord` is Object::kNone.
// False: it is something else, or behind the camera. `depth`: the distance from it. `rows`: two that take the place of the matrix's.
bool corner(const Frame& frame, const DrawCall& draw, const Pipeline& pipeline, const std::vector<uint32_t>& cached, uint32_t index, uint32_t coord, Corner& out, double& depth,
            const Row* rows = nullptr);

}  // namespace gx
