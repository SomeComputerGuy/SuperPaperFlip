// SPDX-License-Identifier: MPL-2.0
#include "gx/frame.h"

namespace gx {

void Frame::clear() {
    indices.clear();
    vertices.clear();
    new_vertices.clear();
    new_textures.clear();
    // a new room brings many, the next frames none
    if (texels.capacity() > 1u << 20) std::vector<uint32_t>().swap(texels);
    texels.clear();
    old_textures.clear();
    objects.clear();
    identities.clear();
    rows.clear();
    states.clear();
    fogs.clear();
    lights.clear();
    indirects.clear();
    views.clear();
    textures.clear();
    draws.clear();
    beside.clear();
    copies.clear();
    triangles = 0;
}

}  // namespace gx
