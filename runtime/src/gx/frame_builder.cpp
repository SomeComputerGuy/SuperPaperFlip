// SPDX-License-Identifier: MPL-2.0
#include "gx/frame_builder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>
#include <utility>

#include "gx/hash.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }

template <class... Groups>
uint32_t revisions(const Registers& r, Groups... g) {
    return (r.revision(g) + ...);
}

// compared and hashed as bytes
static_assert(std::has_unique_object_representations_v<Pipeline> && std::has_unique_object_representations_v<State>);
static_assert(sizeof(Object) == 16 && sizeof(View) == 64);

constexpr uint32_t kPositionRows = 64, kNormalRows = 32;

constexpr Topology topology_of(Primitive p) {
    return p == Primitive::Points ? Topology::Points : p == Primitive::Lines || p == Primitive::LineStrip ? Topology::Lines : Topology::Triangles;
}

// `o` is the first vertex with the object's number above it
void write_indices(Primitive p, uint32_t n, uint32_t o, uint32_t* out) {
    auto triangle = [&](uint32_t a, uint32_t b, uint32_t c) {
        out[0] = o + a;
        out[1] = o + b;
        out[2] = o + c;
        out += 3;
    };
    switch (p) {
    case Primitive::Quads: case Primitive::Quads2: {
        uint32_t i = 0;
        for (; i + 4 <= n; i += 4) {
            triangle(i, i + 1, i + 2);
            triangle(i, i + 2, i + 3);
        }
        if (n - i == 3) triangle(i, i + 1, i + 2);
        return;
    }
    case Primitive::Strip:
        for (uint32_t i = 0; i + 2 < n; ++i) triangle(i + (i & 1), i + 1 - (i & 1), i + 2);
        return;
    case Primitive::Fan:
        for (uint32_t i = 1; i + 1 < n; ++i) triangle(0, i, i + 1);
        return;
    case Primitive::LineStrip:
        for (uint32_t i = 0; i + 1 < n; ++i) {
            *out++ = o + i;
            *out++ = o + i + 1;
        }
        return;
    default:
        for (uint32_t i = 0, m = index_count(p, n); i < m; ++i) *out++ = o + i;
    }
}

}  // namespace

uint32_t index_count(Primitive p, uint32_t n) {
    switch (p) {
    case Primitive::Quads: case Primitive::Quads2: return n / 4 * 6 + (n % 4 == 3 ? 3 : 0);  // three left over are a triangle
    case Primitive::Triangles: return n / 3 * 3;
    case Primitive::Strip: case Primitive::Fan: return n < 3 ? 0 : (n - 2) * 3;
    case Primitive::Lines: return n / 2 * 2;
    case Primitive::LineStrip: return n < 2 ? 0 : (n - 1) * 2;
    default: return n;
    }
}

FrameBuilder::FrameBuilder(const Memory& memory, std::function<void(Frame&)> finished) : watch_(memory), vertices_(watch_), textures_(watch_), copies_(watch_, textures_), finished_(std::move(finished)) {
    start_frame();
}

void FrameBuilder::start_frame() {
    frame_.clear();
    // rows and entries of the old frame's tables
    for (Seen* s : {&textures_seen_, &view_seen_, &position_seen_, &coords_seen_, &values_seen_, &fog_seen_, &lights_seen_, &indirect_seen_, &all_positions_seen_, &all_normals_seen_}) *s = {};
    object_.position = object_.normal = Object::kNone;
    for (int i = 0; i < 8; ++i) state_.coord_rows[i] = state_.second_rows[i] = Object::kNone;
    joined_ = false;
    draws_ = 0;
}

void FrameBuilder::end_frame() {
    if (finished_) finished_(frame_);
    vertices_.next_frame();
    watch_.next_frame();
    start_frame();
    textures_.next_frame(frame_.old_textures);
    if (const std::vector<Copies::Made> old = copies_.next_frame(); !old.empty() && (!quiet_ || quiet_())) {
        for (const Copies::Made& c : old) write_copies(c.shape.address, c.shape.size());
        copies_.drop(old, frame_.old_textures);
    }
}

bool FrameBuilder::write_copies(uint32_t address, uint32_t size) {
    if (!write_copy_) return false;
    const std::vector<Copies::Made> copies = copies_.needed(address, size, frame_.old_textures);
    if (copies.empty()) return false;
    // one that belongs to the unfinished frame is not drawn yet
    const bool ends = std::any_of(copies.begin(), copies.end(), [&](const Copies::Made& c) { return c.frame == copies_.frame(); });
    if (ends) end_frame();
    for (const Copies::Made& c : copies) {
        write_copy_(c);
        watch_.written(c.shape.address, c.shape.size());
    }
    copies_.written(copies);
    // The game may put the bytes into texture memory or somewhere else and draw from there: that is this picture, too. With
    // the formats of 16 bits it has more bits than the bytes, just as when the game draws from the copy's own place.
    for (const Copies::Made& c : copies) {
        const CopyShape& s = c.shape;
        if (copies_.find(s.address, s.size(), s.format, s.width, s.height, 1, frame_.old_textures) != c.number) continue;
        textures_.add_twin(c.number, s.format, s.width, s.height, hash64(watch_.memory().at(s.address, s.size()), s.size()));
    }
    return ends;
}

void FrameBuilder::action(const Registers& r, uint8_t reg, uint32_t value, uint64_t) {
    if (reg == bp::kPaletteLoad) write_copies(r.bp(bp::kPaletteSource) << 5, bits(value, 10, 11) * 32);
    if (reg == bp::kPaletteLoad && !textures_.load_palette(r.bp(bp::kPaletteSource) << 5, value)) return fail("a palette is loaded from outside the memory");
    if (reg == bp::kTexturePreload) {
        write_copies(bits(r.bp(bp::kPreloadSource), 0, 24) << 5, PreloadedTextures::load_bytes(value));
        if (!textures_.preload(r, value)) return fail("a texture is loaded ahead from outside the memory");
    }
    if (reg != bp::kCopy) return;
    Copy c{};
    c.draws = uint32_t(frame_.draws.size());
    c.source = r.bp(bp::kCopyTopLeft);
    c.size = r.bp(bp::kCopySize);
    c.address = r.bp(bp::kCopyAddress);
    c.stride = r.bp(bp::kCopyStride);
    c.scale = r.bp(bp::kCopyScale);
    for (unsigned i = 0; i < 2; ++i) c.filter[i] = r.bp(bp::kCopyFilter + i);
    for (unsigned i = 0; i < 4; ++i) c.samples[i] = r.bp(1 + i);
    c.clear_alpha_red = r.bp(bp::kClearAlphaRed);
    c.clear_green_blue = r.bp(bp::kClearGreenBlue);
    c.clear_depth = r.bp(bp::kClearDepth);
    c.pixel_format = r.bp(bp::kPixelFormat);
    c.blend_mode = r.bp(bp::kBlendMode);
    c.depth_mode = r.bp(bp::kDepthMode);
    c.control = value;
    c.texture = c.to_display() ? Copies::kNone : copies_.add(c, frame_.old_textures);
    frame_.copies.push_back(c);
    joined_ = false;
    between_ = c.to_display() && bits(value, 11, 1);  // it is cleared, too
    if (!c.to_display()) return;
    last_ = c;
    end_frame();
}

void FrameBuilder::scene_drawn() {
    Copy c{};
    c.draws = uint32_t(frame_.draws.size());
    c.texture = Copies::kNone;
    c.scene = true;
    frame_.copies.push_back(c);
    joined_ = false;
}

void FrameBuilder::leave_memory() {
    end_frame();  // whatever it has: the textures it knows are needed or given back
    copies_.drop_all(frame_.old_textures);
}

void FrameBuilder::load_state(const Copy& last_picture, const std::vector<uint8_t>& palettes, const std::vector<uint8_t>& preloaded) {
    textures_.load_state(palettes, preloaded);
    look_again();
    // only its clearing is needed: to nowhere instead of the display
    Copy c = last_ = last_picture;
    c.draws = 0, c.control &= ~(1u << 14), c.texture = Copies::kNone;
    frame_.copies.push_back(c);
    between_ = true;
}

const VertexReader& FrameBuilder::reader(const Registers& r, unsigned format) {
    Reader& k = readers_[format];
    const uint32_t arrays = revisions(r, Group::Arrays);
    if (!k.format.same(revisions(r, Group::VertexParts, Group::VertexFormat0 + format))) {
        k.reader.set_format(r, format);
        k.arrays.same(arrays);
    } else if (!k.arrays.same(arrays)) {
        k.reader.set_arrays(r);
    }
    return k.reader;
}

// Makes settings that do not change the picture the same.
void simplify(Pipeline& p, const uint32_t fog[4]) {
    // the alpha test lets everything pass
    const uint32_t first = bits(p.alpha_test, 0, 3), second = bits(p.alpha_test, 3, 3), logic = p.alpha_test >> 6;
    const bool one_always = first == 7 || second == 7, one_never = first == 0 || second == 0;
    const bool always = logic == 0 ? first == 7 && second == 7 : logic == 1 ? one_always : logic == 2 ? one_always && one_never : first == second && (first == 0 || first == 7);
    if (always) p.alpha_test = 0x3F;
    if (bits(p.depth, 1, 3) == 7 && !(p.depth & 16)) p.depth = 0;
    // the order of depth test and texture counts only if the test sees something else, or the pixel can vanish in between
    if (!(p.depth_texture >> 2) && (always || !p.depth)) p.pixel_format &= ~0x40;
    if (!(p.depth_texture >> 2)) p.depth_texture = 0;

    // fog that is nowhere: distance and start 0
    const uint32_t type = bits(p.fog, 1, 3);
    if (p.fog && !(fog[0] & 0x7FFFF) && !(fog[3] & 0x7FFFF) && type < 6) p.fog = 0;

    if (p.blend & 1) {
        p.blend &= p.blend >> 11 & 1 ? 0x081D : 0x07FD;
    } else {
        p.blend &= p.blend & 2 ? 0xF01E : 0x001C;
    }
    if (bits(p.pixel_format, 0, 3) != 1 || !(p.blend & 16)) p.flags &= ~Pipeline::kDestinationAlpha;
    if (p.topology != Topology::Triangles) p.cull = 0;

    const bool indirect = p.indirect_stages != 0;
    bool moves = false;
    uint32_t swaps = 0;
    for (unsigned i = 0; i < p.stages; ++i) {
        uint32_t &c = p.color_in[i], &a = p.alpha_in[i];
        const bool compares = bits(c, 16, 2) == 3 || (bits(a, 16, 2) == 3 && bits(a, 20, 2) != 3);  // that also looks at the colours
        // a mix with 0 or 255 is one of the two
        if (!compares && bits(c, 4, 4) == 15) c |= 0x0F00;
        else if (!compares && bits(c, 4, 4) == 12) c |= 0xF000;
        if (bits(a, 16, 2) != 3 && bits(a, 7, 3) == 7) a |= 0x1C00;
        moves |= p.indirect[i] != 0;
    }
    bool read_later = p.depth_texture != 0;
    uint32_t coords = 0;
    auto coord_used = [&](uint32_t n) { coords = std::max(coords, n + 1); };
    for (unsigned i = p.stages; i-- > 0;) {
        const uint32_t c = p.color_in[i];
        uint32_t& a = p.alpha_in[i];
        bool texture = false, raster = false, color = false, alpha = false;
        for (unsigned k = 0; k < 16; k += 4) {
            const uint32_t v = bits(c, k, 4);
            texture |= v == 8 || v == 9;
            raster |= v == 10 || v == 11;
            color |= v == 14;
        }
        for (unsigned k = 4; k < 16; k += 3) {
            const uint32_t v = bits(a, k, 3);
            texture |= v == 4;
            raster |= v == 5;
            alpha |= v == 6;
        }
        p.constants[i] &= (color ? 0x1F : 0) | (alpha ? 0x3E0 : 0);
        read_later |= texture;
        uint16_t& order = p.order[i];
        if (!raster) {
            order |= 7 << 7;
            a &= ~3u;
        } else {
            swaps |= 1u << bits(a, 0, 2);
        }
        if (order >> 6 & 1) {
            if (read_later) swaps |= 1u << bits(a, 2, 2);
            else order &= ~0x47;
            read_later = false;
        }
        if (!(order >> 6 & 1)) a &= ~0xCu;
        if (order >> 6 & 1 || moves) {
            if (bits(order, 3, 3) >= p.coords) order &= ~0x38;  // one that does not exist is the first
            coord_used(bits(order, 3, 3));
        } else {
            order &= ~0x38;
        }
    }
    for (unsigned t = 0; t < 4; ++t)
        if (!(swaps >> t & 1)) p.swap[2 * t] = p.swap[2 * t + 1] = 0;
    if (indirect) {
        for (unsigned i = 0; i < p.indirect_stages; ++i) coord_used(bits(p.indirect_order, 6 * i + 3, 3) < p.coords ? bits(p.indirect_order, 6 * i + 3, 3) : 0);
    }

    // coordinates and colours after the last one in use
    p.coords = uint8_t(std::min<uint32_t>(p.coords, coords));
    uint32_t colors = 0;
    for (unsigned i = 0; i < p.stages; ++i)
        if (bits(p.order[i], 7, 3) < 2) colors = std::max(colors, bits(p.order[i], 7, 3) + 1);
    for (unsigned i = 0; i < 8; ++i) {
        if (i >= p.coords) p.coord_source[i] = 0;
        else if (const uint32_t kind = bits(p.coord_source[i], 4, 3); kind > 1) colors = std::max(colors, kind == 2 ? 1u : 2u);
    }
    p.normalize &= (1u << p.coords) - 1;
    p.colors = uint8_t(std::min<uint32_t>(p.colors, colors));
    for (unsigned i = p.colors; i < 2; ++i) p.color_control[i] = p.alpha_control[i] = 0;
}

// Games leave the second matrices on and put a matrix there that changes nothing.
bool FrameBuilder::second_matrices_matter(const Registers& r) const {
    if (!(r.xf(xf::kPostTransform) & 1)) return false;
    static constexpr uint32_t kOne = 0x3F800000;
    const uint32_t* rows = r.xf_words(xf::kPostMatrices);
    for (unsigned i = 0; i < std::min(bits(r.xf(xf::kTexGenCount), 0, 4), 8u); ++i) {
        const uint32_t post = r.xf(xf::kPostTexGen + i);
        if (bits(r.xf(xf::kTexGen + i), 4, 3) != 0) continue;
        if (bits(post, 8, 1)) return true;
        for (uint32_t y = 0; y < 3; ++y) {
            const uint32_t* row = rows + size_t((bits(post, 0, 6) + y) & (kPositionRows - 1)) * 4;
            for (uint32_t x = 0; x < 4; ++x)
                if (x == y ? row[x] != kOne : (row[x] & 0x7FFFFFFF) != 0) return true;
        }
    }
    return false;
}

void FrameBuilder::update_pipeline(const Registers& r, VertexLayout layout, Topology topology) {
    using enum Group;
    const bool had_second = second_matrices_;
    if (!second_seen_.same(revisions(r, PostMatrices, TexGen, OtherXf))) second_matrices_ = second_matrices_matter(r);
    const bool same = pipeline_seen_.same(revisions(r, GenMode, Tev, AlphaTest, DepthTexture, Indirect, Fog, Blend, Depth, PixelFormat, TexGen, Material, OtherXf)) && second_matrices_ == had_second;
    if (same && pipeline_.layout == layout && pipeline_.topology == topology) return;
    Pipeline p = pipeline_;
    if (!same || pipeline_.topology != topology) {
        p = {};
        p.topology = topology;
        const uint32_t gen = r.bp(bp::kGenMode);
        p.stages = uint8_t(bits(gen, 10, 4) + 1);
        p.coords = uint8_t(std::min(bits(r.xf(xf::kTexGenCount), 0, 4), 8u));
        p.colors = uint8_t(std::min(bits(r.xf(xf::kColorCount), 0, 2), 2u));
        p.indirect_stages = uint8_t(std::min(bits(gen, 16, 3), 4u));
        p.cull = uint8_t(bits(gen, 14, 2));
        const uint32_t depth = bits(r.bp(bp::kDepthMode), 0, 5);
        p.depth = uint8_t(depth & 1 ? depth : 0);
        p.pixel_format = r.bp(bp::kPixelFormat) & 0x47;
        p.alpha_test = uint8_t(bits(r.bp(bp::kAlphaTest), 16, 8));
        p.depth_texture = uint8_t(bits(r.bp(bp::kDepthTexture), 0, 4));
        if (bits(r.bp(bp::kFog + 3), 21, 3)) p.fog = uint8_t(bits(r.bp(bp::kFog + 3), 20, 4));
        if (p.fog && bits(r.bp(bp::kFogRange), 10, 1)) p.fog |= 0x80;
        if (bits(gen, 19, 1)) p.flags |= Pipeline::kFlatDepth;
        if (bits(r.bp(bp::kDestinationAlpha), 8, 1)) p.flags |= Pipeline::kDestinationAlpha;
        p.blend = uint16_t(r.bp(bp::kBlendMode));
        for (unsigned i = 0; i < 8; ++i) p.swap[i] = r.bp(bp::kTevSwapAndConstants + i) & 15;
        p.indirect_order = bits(r.bp(bp::kIndirectOrder), 0, 6u * p.indirect_stages);
        for (unsigned i = 0; i < p.stages; ++i) {
            const uint32_t order = r.bp(bp::kTevOrder + i / 2) >> (i & 1 ? 12 : 0);
            p.order[i] = uint16_t(order & (order >> 6 & 1 ? 0x3FF : 0x380));
            p.color_in[i] = r.bp(bp::kTevColorIn + 2 * i);
            p.alpha_in[i] = r.bp(bp::kTevColorIn + 2 * i + 1);
            p.constants[i] = uint16_t(bits(r.bp(bp::kTevSwapAndConstants + i / 2), i & 1 ? 14 : 4, 10));
            p.indirect[i] = r.bp(bp::kIndirectStage + i) & (p.indirect_stages ? 0x1FFFFF : 0x1FE000);  // wrapping needs no indirect texture
        }
        if (second_matrices_) p.vertex_flags |= Pipeline::kSecondMatrices;
        for (unsigned i = 0; i < p.coords; ++i) {
            p.coord_source[i] = r.xf(xf::kTexGen + i);
            if (second_matrices_) p.normalize |= bits(r.xf(xf::kPostTexGen + i), 8, 1) << i;
        }
        for (unsigned i = 0; i < p.colors; ++i) {
            p.color_control[i] = r.xf(xf::kColorControl + i);
            p.alpha_control[i] = r.xf(xf::kAlphaControl + i);
        }
        const uint32_t fog[4] = {r.bp(bp::kFog), r.bp(bp::kFog + 1), r.bp(bp::kFog + 2), r.bp(bp::kFog + 3)};
        simplify(p, fog);
        needs_normals_ = false;
        for (unsigned i = 0; i < p.coords; ++i) needs_normals_ |= bits(p.coord_source[i], 4, 3) == 1;  // bump mapping
        for (unsigned i = 0; i < p.colors; ++i) needs_normals_ |= ((p.color_control[i] | p.alpha_control[i]) >> 1 & 1) != 0;
    }
    p.layout = layout;
    p.topology = topology;
    if (!pipelines_.empty() && !std::memcmp(&p, &pipeline_, sizeof p)) return;
    pipeline_ = p;
    const uint64_t h = hash64(&p, sizeof p);
    const auto [from, to] = pipeline_numbers_.equal_range(h);
    for (auto i = from; i != to; ++i) {
        if (!std::memcmp(&pipelines_[i->second], &p, sizeof p)) {
            pipeline_number_ = i->second;
            return;
        }
    }
    pipeline_number_ = uint32_t(pipelines_.size());
    pipelines_.push_back(p);
    pipeline_numbers_.emplace(h, pipeline_number_);
}

FrameBuilder::Textures FrameBuilder::update_textures(const Registers& r) {
    using enum Group;
    if (textures_seen_.same(revisions(r, GenMode, Tev, Indirect, Texture0, Texture1, Texture2, Texture3, Texture4, Texture5, Texture6, Texture7) + textures_.memory_version() + watch_.epoch() + copies_.version()) && textures_pipeline_ == pipeline_number_) return Textures::Ready;
    textures_pipeline_ = pipeline_number_;
    TextureSet s{};
    // the pipeline is up to date
    for (unsigned i = 0; i < pipeline_.stages; ++i) {
        if (pipeline_.order[i] >> 6 & 1) s.used |= 1u << (pipeline_.order[i] & 7);
    }
    for (unsigned i = 0; i < pipeline_.indirect_stages; ++i) s.used |= 1u << bits(pipeline_.indirect_order, 6 * i, 3);
    for (unsigned i = 0; i < 8; ++i) {
        if (!(s.used >> i & 1)) continue;
        TextureUse& t = s.slot[i];
        t.mode0 = r.texture(i, 0);
        t.mode1 = r.texture(i, 1);
        t.image = r.texture(i, 2);
        t.address = bits(r.texture(i, 5), 0, 24) << 5;
        if (copies_.size() && !preloaded(r, i)) {
            const uint32_t format = bits(t.image, 20, 4), width = bits(t.image, 0, 10) + 1, height = bits(t.image, 10, 10) + 1;
            const uint32_t levels = bits(t.mode0, 5, 2) ? 2 : 1;
            if (texture_format_exists(format)) {
                // with smaller levels, all of them together are less than twice the largest
                const uint32_t size = texture_level_bytes(TextureFormat(format), width, height) * levels;
                t.texture = copies_.find(t.address, size, TextureFormat(format), width, height, levels, frame_.old_textures);
                if (t.texture != Copies::kNone) continue;
                if (write_copies(t.address, size)) return Textures::NewFrame;
            }
        }
        t.texture = textures_.find(r, i, frame_.new_textures, frame_.texels, frame_.old_textures, why_);
        if (t.texture == TextureCache::kNone) return Textures::Failed;
    }
    if (frame_.textures.empty() || !(frame_.textures.back() == s)) frame_.textures.push_back(s);
    return Textures::Ready;
}

// Most of a room is beside, above or below the picture. The place of a side is where x or y is 1 or -1 times w; here a bit
// further, for "Expand" (up to 1.35 times as much is seen, live.cpp) and for what the numbers lose.
bool FrameBuilder::outside(const Registers& r, const Extent& box) {
    constexpr float kSeen = 1.5f;
    if (!sides_seen_.same(revisions(r, Group::Matrices, Group::MatrixIndex, Group::Projection))) {
        float m[3][4], p[6];
        const uint32_t* matrices = r.xf_words(xf::kMatrices);
        const uint32_t row = bits(r.xf(xf::kMatrixIndex0), 0, 6);
        for (uint32_t i = 0; i < 3; ++i) std::memcpy(m[i], matrices + size_t((row + i) & (kPositionRows - 1)) * 4, sizeof m[i]);
        std::memcpy(p, r.xf_words(xf::kProjection), sizeof p);
        const bool flat = r.xf(xf::kProjection + 6) != 0;
        for (int i = 0; i < 4; ++i) {
            const float one = i == 3, other = flat ? one : m[2][i], w = flat ? one : -m[2][i];
            const float x = p[0] * m[0][i] + p[1] * other, y = p[2] * m[1][i] + p[3] * other;
            sides_[0][i] = x - kSeen * w, sides_[1][i] = -x - kSeen * w, sides_[2][i] = y - kSeen * w, sides_[3][i] = -y - kSeen * w;
        }
    }
    for (const auto& s : sides_) {
        float nearest = s[3];
        for (int i = 0; i < 3; ++i) nearest += s[i] * box.middle[i] - std::abs(s[i]) * box.reach[i];
        if (nearest > 0) return true;
    }
    return false;
}

void FrameBuilder::update_view(const Registers& r) {
    if (view_seen_.same(revisions(r, Group::Scissor, Group::Viewport, Group::Projection))) return;
    View v;
    std::memcpy(v.viewport, r.xf_words(xf::kViewport), sizeof v.viewport);
    std::memcpy(v.projection, r.xf_words(xf::kProjection), sizeof v.projection);
    v.scissor[0] = r.bp(bp::kScissorTopLeft);
    v.scissor[1] = r.bp(bp::kScissorBottomRight);
    v.scissor[2] = r.bp(bp::kScissorOffset);
    if (frame_.views.empty() || std::memcmp(&frame_.views.back(), &v, sizeof v)) frame_.views.push_back(v);
}

uint32_t FrameBuilder::rows(const uint32_t* memory, uint32_t width, uint32_t size, uint32_t first, uint32_t count, uint32_t known) {
    Row r[3];
    const bool whole = count > 3;
    if (!whole) {
        bool same = known != Object::kNone;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t* from = memory + size_t((first + i) & (size - 1)) * width;
            r[i] = {from[0], from[1], from[2], width == 4 ? from[3] : 0};
            same = same && frame_.rows[known + i] == r[i];
        }
        if (same) return known;
        frame_.rows.insert(frame_.rows.end(), r, r + count);
        return uint32_t(frame_.rows.size()) - count;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t* from = memory + size_t((first + i) & (size - 1)) * width;
        frame_.rows.push_back({from[0], from[1], from[2], width == 4 ? from[3] : 0});
    }
    return uint32_t(frame_.rows.size()) - count;
}

void FrameBuilder::update_matrices(const Registers& r, uint16_t matrix_bits) {
    using enum Group;
    if (matrix_bits && !all_positions_seen_.same(revisions(r, Matrices))) {
        // two more, so that a matrix from the last row on ends inside
        all_positions_ = rows(r.xf_words(xf::kMatrices), 4, kPositionRows, 0, kPositionRows + 2, Object::kNone);
    }
    const uint16_t own = matrix_bits & 1;
    if (position_seen_.same(revisions(r, Matrices, NormalMatrices, MatrixIndex)) && own == position_bits_ && had_normals_ == needs_normals_) return;
    const uint32_t index = bits(r.xf(xf::kMatrixIndex0), 0, 6);
    // a row that was meant for something else must not be compared
    const uint32_t known = own == position_bits_ ? object_.position : Object::kNone;
    object_.position = own ? all_positions_ : rows(r.xf_words(xf::kMatrices), 4, kPositionRows, index, 3, known);
    if (!needs_normals_) {
        object_.normal = Object::kNone;
    } else if (own) {
        if (!all_normals_seen_.same(revisions(r, NormalMatrices))) all_normals_ = rows(r.xf_words(xf::kNormalMatrices), 3, kNormalRows, 0, kNormalRows + 2, Object::kNone);
        object_.normal = all_normals_;
    } else {
        object_.normal = rows(r.xf_words(xf::kNormalMatrices), 3, kNormalRows, index, 3, own == position_bits_ ? object_.normal : Object::kNone);
    }
    position_bits_ = own;
    had_normals_ = needs_normals_;
}

void FrameBuilder::update_state(const Registers& r, uint16_t matrix_bits) {
    using enum Group;
    const uint16_t coord_bits = matrix_bits >> 1;
    bool look = frame_.states.empty();
    if (!coords_seen_.same(revisions(r, Matrices, PostMatrices, MatrixIndex, TexGen)) || coord_bits != coord_bits_ || coords_pipeline_ != pipeline_number_) {
        coords_pipeline_ = pipeline_number_;
        look = true;
        const bool second = pipeline_.vertex_flags & Pipeline::kSecondMatrices;
        const uint32_t i0 = r.xf(xf::kMatrixIndex0), i1 = r.xf(xf::kMatrixIndex1);
        for (unsigned i = 0; i < 8; ++i) {
            uint32_t& row = state_.coord_rows[i];
            const bool regular = i < pipeline_.coords && bits(pipeline_.coord_source[i], 4, 3) == 0;
            // two rows for S and T, three with Q; what is there is compared, so it must not run over the end
            const uint32_t count = pipeline_.coord_source[i] & 2 ? 3 : 2;
            const uint32_t index = i < 4 ? bits(i0, 6 + 6 * i, 6) : bits(i1, 6 * (i - 4), 6);
            if (!regular) row = Object::kNone;
            else if (coord_bits >> i & 1) row = all_positions_;
            else row = rows(r.xf_words(xf::kMatrices), 4, kPositionRows, index, count, row != Object::kNone && row + count <= frame_.rows.size() ? row : Object::kNone);
            uint32_t& next = state_.second_rows[i];
            if (second && i < pipeline_.coords) next = rows(r.xf_words(xf::kPostMatrices), 4, kPositionRows, bits(r.xf(xf::kPostTexGen + i), 0, 6), 3, next);
            else next = Object::kNone;
        }
        coord_bits_ = coord_bits;
    }
    if (!values_seen_.same(revisions(r, Material, TevColors, TexCoordScale, AlphaTest, Blend, DepthTexture, LineAndPointSize))) {
        look = true;
        for (unsigned i = 0; i < 2; ++i) {
            state_.ambient[i] = r.xf(xf::kAmbient + i);
            state_.material[i] = r.xf(xf::kMaterial + i);
        }
        for (unsigned i = 0; i < 8; ++i) {
            state_.tev_colors[i] = r.tev_color(i);
            state_.tev_constants[i] = r.tev_constant(i);
        }
        for (unsigned i = 0; i < 16; ++i) state_.coord_scale[i] = r.bp(bp::kTexCoordScale + i);
        state_.alpha = bits(r.bp(bp::kAlphaTest), 0, 16) | bits(r.bp(bp::kDestinationAlpha), 0, 8) << 16;
        state_.depth_bias = r.bp(bp::kDepthTextureBias);
        state_.line_and_point_size = r.bp(bp::kLineAndPointSize);
    }
    auto table = [&](bool used, Seen& seen, uint32_t now, uint32_t& number, auto& entries, auto fill) {
        if (used && !seen.same(now)) fill(entries.emplace_back());
        const uint32_t n = used ? uint32_t(entries.size()) - 1 : Object::kNone;
        look |= number != n;
        number = n;
    };
    table(pipeline_.fog != 0, fog_seen_, revisions(r, Fog), state_.fog, frame_.fogs, [&](gx::Fog& f) {
        for (unsigned i = 0; i < 6; ++i) f.range[i] = r.bp(bp::kFogRange + i);
        for (unsigned i = 0; i < 4; ++i) f.param[i] = r.bp(bp::kFog + i);
        f.color = r.bp(bp::kFogColor);
        f.unused = 0;
    });
    bool lit = false;
    for (unsigned i = 0; i < pipeline_.colors; ++i) lit |= ((pipeline_.color_control[i] | pipeline_.alpha_control[i]) >> 1 & 1) != 0;
    lit |= needs_normals_;  // bump mapping looks at a light's place
    table(lit, lights_seen_, revisions(r, Lights), state_.lights, frame_.lights, [&](gx::Lights& l) { std::memcpy(l.words, r.xf_words(xf::kLights), sizeof l.words); });
    table(pipeline_.indirect_stages != 0, indirect_seen_, revisions(r, Indirect), state_.indirect, frame_.indirects, [&](gx::Indirect& d) {
        for (unsigned i = 0; i < 9; ++i) d.matrix[i] = r.bp(bp::kIndirectMatrix + i);
        for (unsigned i = 0; i < 2; ++i) d.scale[i] = r.bp(bp::kIndirectScale + i);
        d.unused = 0;
    });
    if (look && (frame_.states.empty() || std::memcmp(&frame_.states.back(), &state_, sizeof state_))) frame_.states.push_back(state_);
}

void FrameBuilder::draw(const Registers& r, const Draw& d) {
    const uint32_t number = draws_++;
    between_ = false;
    if (!d.count) return;
    const VertexReader& reader = this->reader(r, d.format);
    if (reader.error) return fail(reader.error);

    uint32_t count, use = 0;
    VertexCache::Vertices v;
    const Extent* box = nullptr;
    if (d.list) {
        v = vertices_.find(reader, d, frame_.new_vertices, why_);
        if (v.count < 0) return fail(why_);
        count = uint32_t(v.count);
        use = v.use;
        object_.vertices = v.first_word;
        box = &v.box;
    } else {
        const size_t at = frame_.vertices.size();
        frame_.vertices.resize(at + size_t(d.count) * reader.words);
        std::array<ArrayUse, kArrays> used;
        const int n = decode_vertices(reader, watch_.memory(), d.vertices, d.count, frame_.vertices.data() + at, used, why_);
        if (n < 0) return fail(why_);
        count = uint32_t(n);
        object_.vertices = uint32_t(at);
        frame_.vertices.resize(at + size_t(count) * reader.words);
    }
    const uint32_t indices = index_count(d.primitive, count);
    if (!indices) return;

    const Topology topology = topology_of(d.primitive);
    update_pipeline(r, reader.layout, topology);
    switch (update_textures(r)) {
    case Textures::Ready: break;
    case Textures::NewFrame: return draw(r, d);  // everything again: the copies it needs are in memory now
    case Textures::Failed: return fail(why_);
    }
    // only now: the textures of what is beside the picture are ready when it comes into it
    if (box && !reader.matrix_bits && topology == Topology::Triangles && outside(r, *box)) {
        const Beside b{pipeline_number_, uint32_t(frame_.textures.size()) - 1};
        if (frame_.beside.empty() || frame_.beside.back() != b) frame_.beside.push_back(b);
        return;
    }
    update_view(r);
    update_matrices(r, reader.matrix_bits);
    update_state(r, reader.matrix_bits);

    const uint32_t textures = uint32_t(frame_.textures.size()) - 1, view = uint32_t(frame_.views.size()) - 1, state = uint32_t(frame_.states.size()) - 1;
    const uint32_t object = uint32_t(frame_.objects.size());
    if (joined_) {
        const DrawCall& c = frame_.draws.back();
        joined_ = c.pipeline == pipeline_number_ && c.textures == textures && c.view == view && c.state == state && c.vertices_in_frame == !d.list && c.object_count < objects_in_one_;
    }
    if (!joined_) frame_.draws.push_back({uint32_t(frame_.indices.size()), 0, object, 0, pipeline_number_, textures, view, state, !d.list});
    joined_ = true;
    DrawCall& c = frame_.draws.back();
    frame_.objects.push_back(object_);
    frame_.identities.push_back({d.list ? d.list->address : 0, d.list ? d.list_offset : number, use, uint16_t(count), d.primitive});
    const size_t at = frame_.indices.size();
    frame_.indices.resize(at + indices);
    write_indices(d.primitive, count, c.object_count << 16, frame_.indices.data() + at);
    ++c.object_count;
    c.index_count += indices;
    if (topology == Topology::Triangles) frame_.triangles += indices / 3;
}

}  // namespace gx
