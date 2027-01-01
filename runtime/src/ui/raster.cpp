#include "raster.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace ui {
namespace {

constexpr int kRows = 4, kColumns = 8;

void widen(float& left, float& right, float from, float to) {
    left = std::min(left, from);
    right = std::max(right, to);
}

void cross(const Hull& h, float y, float& left, float& right) {
    for (int k = 0; k < 3; k++) {
        const int n = (k + 1) % 3;
        const float ya = h.y[k], yb = h.y[n];
        if (std::min(ya, yb) > y || std::max(ya, yb) < y) continue;
        if (ya == yb) {
            widen(left, right, std::min(h.x[k], h.x[n]), std::max(h.x[k], h.x[n]));
            continue;
        }
        const float x = h.x[k] + (h.x[n] - h.x[k]) * (y - ya) / (yb - ya);
        widen(left, right, x, x);
    }
}

void cross_grown(const Hull& h, float grow, float y, float& left, float& right) {
    for (int k = 0; k < 3; k++) {
        const int n = (k + 1) % 3;
        const float dy = y - h.y[k];
        if (std::fabs(dy) <= grow) {
            const float half = std::sqrt(grow * grow - dy * dy);
            widen(left, right, h.x[k] - half, h.x[k] + half);
        }
        const float ex = h.x[n] - h.x[k], ey = h.y[n] - h.y[k], far = std::hypot(ex, ey);
        if (far < 1e-6f) continue;
        const float ox = -ey / far * grow, oy = ex / far * grow;
        const Hull a{{h.x[k] - ox, h.x[n] - ox, h.x[n] + ox}, {h.y[k] - oy, h.y[n] - oy, h.y[n] + oy}};
        const Hull b{{h.x[k] - ox, h.x[n] + ox, h.x[k] + ox}, {h.y[k] - oy, h.y[n] + oy, h.y[k] + oy}};
        cross(a, y, left, right);
        cross(b, y, left, right);
    }
}

}  // namespace

Raster::Raster(int w, int h) : w_(std::max(1, w)), h_(std::max(1, h)), pixels_((size_t)w_ * h_ * 4) {}

Mask Raster::mask(const Shape& shape, float grow, float down) const {
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (const Hull& h : shape)
        for (int k = 0; k < 3; k++) {
            widen(l, r, h.x[k], h.x[k]);
            widen(t, b, h.y[k], h.y[k]);
        }
    Mask m;
    m.x = std::max(0, (int)std::floor(l - grow));
    m.y = std::max(0, (int)std::floor(t - grow + down));
    m.w = std::max(0, std::min(w_, (int)std::ceil(r + grow)) - m.x);
    m.h = std::max(0, std::min(h_, (int)std::ceil(b + grow + down)) - m.y);
    if (!m.w || !m.h) return m;
    std::vector<uint32_t> bits((size_t)m.w * m.h);
    for (const Hull& h : shape) {
        const float top = std::min({h.y[0], h.y[1], h.y[2]}) - grow + down, bottom = std::max({h.y[0], h.y[1], h.y[2]}) + grow + down;
        const int first = std::max(0, (int)std::floor((top - m.y) * kRows)), last = std::min(m.h * kRows - 1, (int)std::ceil((bottom - m.y) * kRows));
        for (int row = first; row <= last; row++) {
            const float y = m.y + (row + 0.5f) / kRows - down;
            float left = 1e9f, right = -1e9f;
            cross(h, y, left, right);
            if (grow > 0) cross_grown(h, grow, y, left, right);
            const int from = std::max(0, (int)std::ceil((left - m.x) * kColumns - 0.5f)), to = std::min(m.w * kColumns, (int)std::ceil((right - m.x) * kColumns - 0.5f));
            if (from >= to) continue;
            uint32_t* line = &bits[(size_t)(row / kRows) * m.w];
            const int shift = row % kRows * kColumns;
            for (int px = from / kColumns; px * kColumns < to; px++) {
                const int a = std::max(0, from - px * kColumns), z = std::min(kColumns, to - px * kColumns);
                line[px] |= ((1u << z) - (1u << a)) << shift;
            }
        }
    }
    m.cover.resize(bits.size());
    for (size_t i = 0; i < bits.size(); i++) m.cover[i] = (uint8_t)((std::popcount(bits[i]) * 255 + 16) / (kRows * kColumns));
    return m;
}

void Raster::fill(const Mask& m, uint32_t rgb, float alpha) {
    const int part = (int)std::lround(alpha * 255), c[3] = {(int)(rgb >> 16 & 255), (int)(rgb >> 8 & 255), (int)(rgb & 255)};
    for (int y = m.y; y < m.y + m.h; y++) {
        uint8_t* p = at(m.x, y);
        const uint8_t* v = &m.cover[(size_t)(y - m.y) * m.w];
        for (int x = m.x; x < m.x + m.w; x++, p += 4, v++) {
            if (!*v) continue;
            int a = *v * part / 255;
            if (!a) continue;
            for (int k = 0; k < 3; k++) p[k] = (uint8_t)((c[k] * a + p[k] * (255 - a) + 127) / 255);
            p[3] = (uint8_t)(a + (p[3] * (255 - a) + 127) / 255);
        }
    }
}

}  // namespace ui
