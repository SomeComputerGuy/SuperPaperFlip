// SPDX-License-Identifier: MPL-2.0
#include "gx/empty_cells.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

#include "gx/vertices.h"

namespace gx {
namespace {

constexpr uint32_t bits(uint32_t v, unsigned low, unsigned n) { return (v >> low) & ((1u << n) - 1); }
constexpr int signed_part(uint32_t v, unsigned low) { return int(bits(v, low, 11) ^ 1024) - 1024; }

bool passes(int value, int reference, uint32_t how) { return ((how & 1) && value < reference) || ((how & 2) && value == reference) || ((how & 4) && value > reference); }

float number(uint32_t word) {
    float f;
    std::memcpy(&f, &word, 4);
    return f;
}

struct Corner {
    double x, y, s, t;  // on the screen in pixels of the game, in the texture in texels
};

// As gx.vert does it, for coordinates that are a matrix times a position or a coordinate of the vertex.
bool corner(const Frame& f, const DrawCall& d, const Pipeline& p, const std::vector<uint32_t>& cached, uint32_t index, uint32_t coord, Corner& out, double& depth) {
    const Object& o = f.objects[d.first_object + (index >> 16)];
    const uint32_t* v = (d.vertices_in_frame ? f.vertices.data() : cached.data()) + o.vertices + (index & 0xFFFF) * layout_words(p.layout);
    const View& view = f.views[d.view];
    const State& state = f.states[d.state];
    auto dot = [&](uint32_t row, const double (&q)[4]) {
        const Row& r = f.rows[row];
        return number(r[0]) * q[0] + number(r[1]) * q[1] + number(r[2]) * q[2] + number(r[3]) * q[3];
    };
    double at[4] = {0, 0, 0, 1}, q[3];
    for (uint32_t i = 0; i < 3; ++i) at[i] = number(v[layout_offset(p.layout, part::kPosition) + i]);
    const uint32_t rows = o.position + (p.layout & part::kMatrices ? v[0] & 63 : 0);
    for (uint32_t i = 0; i < 3; ++i) q[i] = dot(rows + i, at);
    const bool flat = view.projection[6] != 0;
    const double w = flat ? 1 : -q[2], other = flat ? 1 : q[2];
    if (!(w > 0)) return false;
    depth = w;
    out.x = (number(view.projection[0]) * q[0] + number(view.projection[1]) * other) / w * number(view.viewport[0]) + number(view.viewport[3]) - 2.0 * bits(view.scissor[2], 0, 10);
    out.y = (number(view.projection[2]) * q[1] + number(view.projection[3]) * other) / w * number(view.viewport[1]) + number(view.viewport[4]) - 2.0 * bits(view.scissor[2], 10, 10);

    const uint32_t source = p.coord_source[coord], from = bits(source, 7, 5);
    double c[4] = {0, 0, 1, 1};
    if (from == 0) {
        for (uint32_t i = 0; i < 3; ++i) c[i] = at[i];
    } else {
        const uint16_t which = uint16_t(part::kCoord0 << (from - 5));
        if (!(p.layout & which)) return false;
        for (uint32_t i = 0; i < 2; ++i) c[i] = number(v[layout_offset(p.layout, which) + i]);
    }
    if (!(source & 4)) c[2] = 1;
    const uint32_t matrix = p.layout & part::kMatrices ? coord < 4 ? bits(v[0], 6 + 6 * coord, 6) : bits(v[1], 6 * (coord - 4), 6) : 0;
    const uint32_t first = state.coord_rows[coord] + matrix;
    out.s = dot(first, c) * (bits(state.coord_scale[2 * coord], 0, 16) + 1.0);
    out.t = dot(first + 1, c) * (bits(state.coord_scale[2 * coord + 1], 0, 16) + 1.0);
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.s) && std::isfinite(out.t);
}

// The cells that texels `from` to `to` lie in along one side, as bits; `wrap` as in the register.
uint32_t cells_of(double from, double to, uint32_t size, uint32_t count, uint32_t wrap) {
    const double cell = double((size + count - 1) / count);
    if (to - from >= size) return ~0u;
    uint32_t found = 0;
    auto add = [&](double a, double b) {  // inside the texture
        const uint32_t first = uint32_t(std::clamp(a, 0.0, size - 1.0) / cell), last = uint32_t(std::clamp(b, 0.0, size - 1.0) / cell);
        found |= (last - first == 31 ? ~0u : (1u << (last - first + 1)) - 1) << first;
    };
    if (wrap != 1 && wrap != 2) {
        add(from, to);
        return found;
    }
    for (double n = std::floor(from / size), end = std::floor(to / size); n <= end; ++n) {
        double a = std::max(from - n * size, 0.0), b = std::min(to - n * size, double(size));
        if (wrap == 2 && std::fmod(std::fabs(n), 2.0) == 1.0) {
            const double turned = size - a;
            a = size - b;
            b = turned;
        }
        add(a, b);
    }
    return found;
}

}  // namespace

EmptyCells EmptyCells::of(const uint32_t* texels, uint32_t width, uint32_t height, bool around) {
    EmptyCells r;
    if (width < 64 || height < 64) return r;
    const uint32_t cell_width = (width + kColumns - 1) / kColumns, cell_height = (height + kRows - 1) / kRows;
    auto drawn = [&](uint32_t x, uint32_t y) { return texels[size_t(y) * width + x] >> 24; };
    // the texels beside a cell; at the texture's edges those of the other side, as it may repeat
    auto drawn_beside = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        const uint32_t left = (x0 + width - 1) % width, right = x1 % width, above = (y0 + height - 1) % height, below = y1 % height;
        for (uint32_t x = x0; x < x1; ++x)
            if (drawn(x, above) || drawn(x, below)) return true;
        for (uint32_t y = y0; y < y1; ++y)
            if (drawn(left, y) || drawn(right, y)) return true;
        return drawn(left, above) || drawn(right, above) || drawn(left, below) || drawn(right, below);
    };
    uint32_t any = 0;
    for (uint32_t row = 0; row * cell_height < height; ++row) {
        const uint32_t end = std::min((row + 1) * cell_height, height);
        for (uint32_t column = 0; column * cell_width < width; ++column) {
            const uint32_t from = column * cell_width, count = std::min(cell_width, width - from);
            uint32_t alpha = 0;
            for (uint32_t y = row * cell_height; y < end && !(alpha >> 24); ++y)
                for (uint32_t x = 0; x < count; ++x) alpha |= texels[size_t(y) * width + from + x];
            if (!(alpha >> 24) && !(around && drawn_beside(from, row * cell_height, from + count, end))) r.empty[row] |= 1u << column;
        }
        any |= r.empty[row];
    }
    if (any) r.width = width, r.height = height;
    return r;
}

bool empty_is_invisible(const Pipeline& p, const State& state, uint32_t slot) {
    if (p.topology != Topology::Triangles || p.indirect_stages || p.depth_texture) return false;
    // where the pixel vanishes the depth must stay, too
    const bool writes_depth = (p.depth & 1) && (p.depth & 16), early = p.pixel_format & 0x40;
    // the alpha of the registers, as far as it is known
    std::optional<int> reg[4];
    for (int i = 0; i < 4; ++i) reg[i] = signed_part(state.tev_colors[2 * i], 12);
    uint32_t last = 0;
    for (uint32_t n = 0; n < p.stages; ++n) {
        const uint32_t a = p.alpha_in[n], order = p.order[n], constant = bits(p.constants[n], 5, 5);
        if (bits(a, 16, 2) == 3) return false;  // compares
        std::optional<int> tex;
        const uint32_t table = bits(a, 2, 2);
        // the swap table takes the alpha from alpha
        if ((order >> 6 & 1) && bits(order, 0, 3) == slot && bits(p.swap[2 * table + 1], 2, 2) == 3) tex = 0;
        std::optional<int> konst;
        if (constant < 8) konst = int((8 - constant) * 32) - (constant < 4 ? 1 : 0);
        auto input = [&](uint32_t v) -> std::optional<int> { return v < 4 ? reg[v] : v == 4 ? tex : v == 6 ? konst : v == 7 ? std::optional<int>(0) : std::nullopt; };
        auto low = [](std::optional<int> v) { return v ? std::optional<int>(*v & 255) : v; };
        const auto x = low(input(bits(a, 13, 3))), y = low(input(bits(a, 10, 3))), m = low(input(bits(a, 7, 3))), d = input(bits(a, 4, 3));
        std::optional<int> r;
        // the only mix that is looked into is one that is 0
        const bool nothing = (x == 0 && y == 0) || (x == 0 && m == 0);
        if (nothing && d && !bits(a, 16, 2) && !bits(a, 20, 2)) r = (a >> 19 & 1) ? std::clamp(*d, 0, 255) : std::clamp(*d, -1024, 1023);
        last = bits(a, 22, 2);
        reg[last] = r;
    }
    if (!reg[last] || (*reg[last] & 255)) return false;
    const uint32_t logic = p.alpha_test >> 6;
    const bool first = passes(0, int(state.alpha & 255), p.alpha_test & 7), second = passes(0, int(state.alpha >> 8 & 255), p.alpha_test >> 3 & 7);
    const bool stays = logic == 0 ? first && second : logic == 1 ? first || second : logic == 2 ? first != second : first == second;
    if (!stays) return !(writes_depth && early);
    // blended with its alpha, 0 times itself and once what was there
    return !writes_depth && (p.blend & 1) && !(p.blend >> 11 & 1) && bits(p.blend, 8, 3) == 4 && bits(p.blend, 5, 3) == 5 && !(p.flags & Pipeline::kDestinationAlpha);
}

bool filled_parts(const Frame& f, const DrawCall& d, const Pipeline& p, const std::vector<uint32_t>& cached, const EmptyCells& cells, uint32_t slot, const ScreenPart& inside,
                  std::vector<ScreenPart>& parts) {
    parts.clear();
    if (!cells.width || d.index_count != 6 || p.flags & Pipeline::kFlatDepth || !empty_is_invisible(p, f.states[d.state], slot)) return false;
    // all stages that read it use one coordinate
    uint32_t coord = ~0u;
    for (uint32_t n = 0; n < p.stages; ++n) {
        if (!(p.order[n] >> 6 & 1) || bits(p.order[n], 0, 3) != slot) continue;
        uint32_t c = bits(p.order[n], 3, 3);
        if (c >= p.coords) c = 0;
        if (coord != ~0u && coord != c) return false;
        coord = c;
    }
    if (coord >= p.coords) return false;
    const uint32_t source = p.coord_source[coord], from = bits(source, 7, 5);
    if (bits(source, 4, 3) || (source & 2) || (from && (from < 5 || from > 12)) || (p.vertex_flags & Pipeline::kSecondMatrices)) return false;

    Corner c[6];
    double w[6];
    for (uint32_t i = 0; i < 6; ++i) {
        if (!corner(f, d, p, cached, f.indices[d.first_index + i], coord, c[i], w[i])) return false;
        if (std::fabs(w[i] - w[0]) > 1e-5 * w[0]) return false;  // seen at an angle
    }
    // from the screen to the texture: the same for both triangles
    const double x1 = c[1].x - c[0].x, y1 = c[1].y - c[0].y, x2 = c[2].x - c[0].x, y2 = c[2].y - c[0].y, area = x1 * y2 - x2 * y1;
    if (std::fabs(area) < 1) return false;
    const double s1 = c[1].s - c[0].s, s2 = c[2].s - c[0].s, t1 = c[1].t - c[0].t, t2 = c[2].t - c[0].t;
    const double sx = (s1 * y2 - s2 * y1) / area, sy = (s2 * x1 - s1 * x2) / area, tx = (t1 * y2 - t2 * y1) / area, ty = (t2 * x1 - t1 * x2) / area;
    double left = c[0].x, right = left, top = c[0].y, bottom = top;
    for (const Corner& k : c) {
        const double s = c[0].s + sx * (k.x - c[0].x) + sy * (k.y - c[0].y), t = c[0].t + tx * (k.x - c[0].x) + ty * (k.y - c[0].y);
        if (std::fabs(s - k.s) > 0.05 || std::fabs(t - k.t) > 0.05) return false;
        left = std::min(left, k.x), right = std::max(right, k.x), top = std::min(top, k.y), bottom = std::max(bottom, k.y);
    }
    ScreenPart all = inside;
    // one pixel more, where the edge lies is not for us to say
    all.x0 = std::max(all.x0, int(std::floor(std::max(left, -4096.0))) - 1), all.x1 = std::min(all.x1, int(std::ceil(std::min(right, 4096.0))) + 1);
    all.y0 = std::max(all.y0, int(std::floor(std::max(top, -4096.0))) - 1), all.y1 = std::min(all.y1, int(std::ceil(std::min(bottom, 4096.0))) + 1);
    if (all.x0 >= all.x1 || all.y0 >= all.y1 || (all.x1 - all.x0) * (all.y1 - all.y0) < 64 * 64) return false;

    // Level on the screen, as such layers are: columns and rows can be looked at on their own. A linear filter reads
    // half a texel away; the rest of the margin is for rounding, and for what is not quite level.
    const double slant_s = std::fabs(sy) * (all.y1 - all.y0), slant_t = std::fabs(tx) * (all.x1 - all.x0);
    if (slant_s > 2 || slant_t > 2) return false;
    constexpr int kSquare = 16, kSquares = 640 / kSquare + 1;
    if (all.x0 < 0 || all.x1 > 640) return false;
    const TextureUse& use = f.textures[d.textures].slot[slot];
    const uint32_t cell_width = (cells.width + EmptyCells::kColumns - 1) / EmptyCells::kColumns, columns = (cells.width + cell_width - 1) / cell_width;
    const uint32_t cell_height = (cells.height + EmptyCells::kRows - 1) / EmptyCells::kRows, rows = (cells.height + cell_height - 1) / cell_height;
    auto end_of = [](int v, int last) { return std::min((v / kSquare + 1) * kSquare, last); };
    uint32_t seen[kSquares];  // columns of the texture in each column of squares
    int count = 0;
    for (int x = all.x0; x < all.x1; x = end_of(x, all.x1)) {
        const double from = c[0].s + sx * (x - c[0].x) + sy * (all.y0 - c[0].y), to = from + sx * (end_of(x, all.x1) - x);
        seen[count++] = cells_of(std::min(from, to) - 1 - slant_s, std::max(from, to) + 1 + slant_s, cells.width, EmptyCells::kColumns, bits(use.mode0, 0, 2)) & (columns == 32 ? ~0u : (1u << columns) - 1);
    }
    uint32_t filled = 0;
    size_t above = 0;  // where the parts of the row before begin
    for (int y = all.y0; y < all.y1;) {
        const int y_end = end_of(y, all.y1);
        const double from = c[0].t + tx * (all.x0 - c[0].x) + ty * (y - c[0].y), to = from + ty * (y_end - y);
        const uint32_t lines = cells_of(std::min(from, to) - 1 - slant_t, std::max(from, to) + 1 + slant_t, cells.height, EmptyCells::kRows, bits(use.mode0, 2, 2));
        uint32_t here = 0;  // columns of the texture with something in these lines
        for (uint32_t n = 0; n < rows; ++n)
            if (lines >> n & 1) here |= ~cells.empty[n];
        const size_t row = parts.size();
        int square = 0;
        for (int x = all.x0; x < all.x1; ++square) {
            const int x_end = end_of(x, all.x1);
            if (here & seen[square]) {
                filled += uint32_t((x_end - x) * (y_end - y));
                if (parts.size() > row && parts.back().x1 == x) parts.back().x1 = x_end;
                else parts.push_back({x, y, x_end, y_end});
            }
            x = x_end;
        }
        // the same as above: one part
        const size_t found = parts.size() - row;
        if (found && found == row - above && std::equal(parts.begin() + above, parts.begin() + row, parts.begin() + row, [](const ScreenPart& a, const ScreenPart& b) { return a.x0 == b.x0 && a.x1 == b.x1 && a.y1 == b.y0; })) {
            for (size_t i = above; i < row; ++i) parts[i].y1 = y_end;
            parts.resize(row);
        } else {
            above = row;
        }
        y = y_end;
    }
    constexpr size_t kMost = 96;
    return parts.size() <= kMost && filled * 4 <= uint32_t((all.x1 - all.x0) * (all.y1 - all.y0)) * 3;
}

}  // namespace gx
