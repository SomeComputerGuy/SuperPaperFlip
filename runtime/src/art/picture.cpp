#include "picture.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

#include "../gx/hash.h"
#include "../gx/texture_decode.h"

namespace art {
namespace {

using Point = std::array<float, 4>;  // colours multiplied with the alpha

struct Plane {
    int w, h;
    std::vector<Point> points;
};

// Along the rows, and turned: twice gives the whole picture. `weights[k]` are those of point k of `times`, from `from` on.
Plane filtered(const Plane& in, int times, const std::vector<std::vector<float>>& weights, int from) {
    Plane out{in.h, in.w * times, std::vector<Point>((size_t)in.w * (size_t)times * (size_t)in.h)};
    for (int y = 0; y < in.h; y++)
        for (int x = 0; x < in.w * times; x++) {
            const std::vector<float>& weight = weights[(size_t)(x % times)];
            Point sum{};
            for (int i = 0; i < (int)weight.size(); i++) {
                const int there = std::clamp(x / times + from + i, 0, in.w - 1);
                const Point& p = in.points[(size_t)y * (size_t)in.w + (size_t)there];
                for (size_t c = 0; c < 4; c++) sum[c] += p[c] * weight[(size_t)i];
            }
            out.points[(size_t)x * (size_t)in.h + (size_t)y] = sum;
        }
    return out;
}

void even(std::vector<float>& weights) {
    float sum = 0;
    for (const float w : weights) sum += w;
    for (float& w : weights) w /= sum;
}

}  // namespace

// Lanczos, then the difference to a softened copy is added
Picture enlarged(const Picture& p, int times) {
    constexpr int kReach = 3;
    constexpr float kPi = 3.14159265f, kSharper = 1.2f;
    Plane in{p.w, p.h, {}};
    for (const uint32_t v : p.pixels) {
        const float a = (float)(v >> 24);
        in.points.push_back({(float)(v & 0xFF) * a / 255, (float)(v >> 8 & 0xFF) * a / 255, (float)(v >> 16 & 0xFF) * a / 255, a});
    }
    std::vector<std::vector<float>> weights((size_t)times), soft(1);
    for (int k = 0; k < times; k++) {
        const float middle = ((float)k + 0.5f) / (float)times - 0.5f;
        for (int i = -kReach; i <= kReach; i++) {
            const float x = kPi * ((float)i - middle);
            weights[(size_t)k].push_back(std::fabs(x) < 1e-4f ? 1 : std::fabs(x) >= kPi * kReach ? 0 : kReach * std::sin(x) * std::sin(x / kReach) / (x * x));
        }
        even(weights[(size_t)k]);
    }
    const float wide = (float)times * 2 / 3;
    const int far = 2 * times;
    for (int i = -far; i <= far; i++) soft[0].push_back(std::exp(-(float)(i * i) / (2 * wide * wide)));
    even(soft[0]);
    const Plane large = filtered(filtered(in, times, weights, -kReach), times, weights, -kReach);
    const Plane softened = filtered(filtered(large, 1, soft, -far), 1, soft, -far);

    Picture out;
    out.w = large.w;
    out.h = large.h;
    out.repeat_s = p.repeat_s;
    out.repeat_t = p.repeat_t;
    for (size_t i = 0; i < large.points.size(); i++) {
        const auto sharp = [&](size_t c, float most) { return std::clamp(large.points[i][c] + kSharper * (large.points[i][c] - softened.points[i][c]), 0.0f, most); };
        const float a = std::round(sharp(3, 255));
        uint32_t v = (uint32_t)a << 24;
        for (size_t c = 0; c < 3 && a > 0; c++) v |= (uint32_t)std::lround(sharp(c, a) * 255 / a) << (8 * c);
        out.pixels.push_back(v);
    }
    return out;
}

uint32_t pictures(const Bytes& tpl) {
    if (tpl.size() < 12 || tpl.u32(0) != 0x0020AF30) return 0;
    const uint32_t n = tpl.u32(4);
    return tpl.has(tpl.u32(8), n, 8) ? n : 0;
}

bool picture(const Bytes& tpl, uint32_t index, Picture& out) {
    if (index >= pictures(tpl)) return false;
    const uint64_t entry = tpl.u32(8) + 8ull * index, image = tpl.u32(entry), palette = tpl.u32(entry + 4);
    const uint32_t h = tpl.u16(image), w = tpl.u16(image + 2), f = tpl.u32(image + 4), s = tpl.u32(image + 12), t = tpl.u32(image + 16);
    if (tpl.bad() || !w || !h || w > (uint32_t)kMostSide || h > (uint32_t)kMostSide || !gx::texture_format_exists(f)) return false;
    const auto format = (gx::TextureFormat)f;
    const uint8_t* const data = tpl.range(tpl.u32(image + 8), gx::texture_level_bytes(format, w, h));
    if (!data) return false;
    std::vector<uint8_t> colours;
    uint32_t kind = 0;
    if (gx::has_palette(format)) {
        const uint32_t count = std::min<uint32_t>(tpl.u16(palette), gx::palette_entries(format));
        kind = tpl.u32(palette + 4);
        const uint8_t* const from = tpl.range(tpl.u32(palette + 8), count, 2);
        if (!palette || !from || kind > 2) return false;
        colours.assign(gx::palette_entries(format) * 2, 0);
        std::copy_n(from, count * 2, colours.begin());
    }
    out.w = (int)w;
    out.h = (int)h;
    out.repeat_s = s == 1;
    out.repeat_t = t == 1;
    out.pixels.assign((size_t)w * h, 0);
    out.texture = gx::hash64(data, gx::texture_level_bytes(format, w, h));
    gx::decode_texture(format, w, h, data, colours.data(), (gx::PaletteFormat)kind, out.pixels.data());
    // the smaller levels follow in the file
    out.smaller.clear();
    const uint32_t most = std::min<uint32_t>(tpl.u8(image + 34), (uint32_t)std::bit_width(std::max(w, h)) - 1);
    uint64_t at = (uint64_t)tpl.u32(image + 8) + gx::texture_level_bytes(format, w, h);
    for (uint32_t l = 1; l <= most; l++) {
        const uint32_t lw = std::max(w >> l, 1u), lh = std::max(h >> l, 1u), size = gx::texture_level_bytes(format, lw, lh);
        if (!tpl.has(at, size)) break;
        gx::decode_texture(format, lw, lh, tpl.range(at, size), colours.data(), (gx::PaletteFormat)kind, out.smaller.emplace_back((size_t)lw * lh).data());
        at += size;
    }
    return !tpl.bad();
}

bool picture(const Bytes& tpl, uint32_t index, const Larger& larger, int most, Picture& out) {
    if (!picture(tpl, index, out)) return false;
    Picture now;
    if (!larger || !larger(out.texture, most, now)) return true;
    out.w = now.w, out.h = now.h;
    out.pixels = std::move(now.pixels);
    out.smaller.clear();
    return true;
}

std::vector<Bytes> packed_pictures(const Bytes& a, int deep) {
    std::vector<Bytes> out;
    if (a.size() < 32 || a.u32(0) != 0x55AA382D) return out;
    const uint64_t table = a.u32(4), count = a.u32(table + 8);
    if (!a.has(table, count, 12)) return out;
    for (uint64_t at = table + 12; at < table + 12 * count; at += 12) {
        if (a.u8(at) || !a.has(a.u32(at + 4), a.u32(at + 8))) continue;  // a folder, or damaged
        const Bytes file = a.part(a.u32(at + 4), a.u32(at + 8));
        if (pictures(file)) out.push_back(file);
        else if (deep)
            for (const Bytes& inner : packed_pictures(file, deep - 1)) out.push_back(inner);
    }
    return out;
}

Bytes packed_file(const Bytes& a, const std::string& path) {
    const Bytes none(nullptr, 0);
    if (a.size() < 32 || a.u32(0) != 0x55AA382D) return none;
    const uint64_t table = a.u32(4), count = a.u32(table + 8), names = table + 12 * count;
    if (!a.has(table, count, 12)) return none;
    // a folder's entry says where its content ends; what does not belong to the way to `path` is skipped
    uint64_t end = count;
    size_t from = 0;
    for (uint64_t i = 1; i < end;) {
        const uint64_t at = table + 12 * i;
        const uint32_t kind = a.u32(at);
        const bool folder = kind >> 24;
        const size_t to = std::min(path.find('/', from), path.size());
        if (a.name(names + (kind & 0xFFFFFF), 256) == path.substr(from, to - from) && folder == (to < path.size())) {
            if (!folder) return a.part(a.u32(at + 4), a.u32(at + 8));
            end = std::min<uint64_t>(end, a.u32(at + 8));
            from = to + 1;
            i++;
        } else i = folder ? std::max<uint64_t>(i + 1, a.u32(at + 8)) : i + 1;
    }
    return none;
}

}  // namespace art
