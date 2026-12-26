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
    copies.clear();
    triangles = 0;
}

void copy_vertices(const Frame& f, const DrawCall& d, VertexLayout layout, const std::vector<uint32_t>& cached,
                   std::vector<uint32_t>& vertices, std::vector<uint32_t>& indices) {
    const uint32_t words = layout_words(layout);
    // indices are in the order of the objects
    uint32_t object = ~0u, start = 0, next = 0;
    for (uint32_t i = 0; i < d.index_count; ++i) {
        const uint32_t index = f.indices[d.first_index + i];
        if (index >> 16 != object) {
            object = index >> 16;
            start = next;
            const uint32_t from = f.objects[d.first_object + object].vertices, count = f.identities[d.first_object + object].vertices;
            const uint32_t* v = (from & Object::kInFrame ? f.vertices.data() : cached.data()) + (from & ~Object::kInFrame);
            const size_t at = vertices.size();
            vertices.resize(at + size_t(count) * (words + 1));
            uint32_t* out = vertices.data() + at;
            for (uint32_t k = 0; k < count; ++k) {
                *out++ = object;
                for (uint32_t w = 0; w < words; ++w) *out++ = *v++;
            }
            next += count;
        }
        indices.push_back(start + (index & 0xFFFF));
    }
}

}  // namespace gx
