// SPDX-License-Identifier: MPL-2.0
#include "room_plan.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace hud {
namespace {

constexpr float kReach = 6, kNarrow = 17, kBand = 110, kNearest = 3, kLargestScale = 14.3f, kScrolls = 1.6f, kFlat = .05f, kInAir = 12;
constexpr int kSlots = 10, kLargest = 4096, kPixels = 3000000;
bool liquid(AreaKind k) { return k == Water || k == Spikes; }
bool ground(AreaKind k) { return k != Obstacle && !liquid(k); }
float top_of(const float* f) { return std::max({f[1], f[4], f[7]}); }
double area_of(const float* f) { return std::fabs((f[3] - f[0]) * (f[8] - f[2]) - (f[5] - f[2]) * (f[6] - f[0])); }

float slope_of(const float* f) {
    const float ux = f[3] - f[0], uy = f[4] - f[1], uz = f[5] - f[2], vx = f[6] - f[0], vy = f[7] - f[1], vz = f[8] - f[2];
    const float up = std::fabs(uz * vx - ux * vz);
    return up == 0 ? kMost : std::hypot(uy * vz - uz * vy, ux * vy - uy * vx) / up;
}

struct Extent {
    float left = kMost, top = kMost, right = kLeast, bottom = kLeast;
    void reach(float x, float z, float more) {
        left = std::min(left, x - more);
        top = std::min(top, z - more);
        right = std::max(right, x + more);
        bottom = std::max(bottom, z + more);
    }
};

uint32_t tone(AreaKind kind, uint32_t floor) {
    switch (kind) {
    case Water: return 0x5C9CBC;
    case Spikes: return 0xA8463C;
    case Cloud: return mix(floor, 0xFFFFFF, .6f);
    case Ladder: return mix(floor, 0xD8AE78, .7f);
    default: return floor;
    }
}

std::vector<float> heights(const Ground& r, float lo, float high, int steps) {
    std::vector<double> size((size_t)steps * kSlots);
    std::vector<float> from(steps);
    const int slots = (int)size.size();
    for (size_t i = 0; i < r.kinds.size(); i++)
        if (ground(r.kinds[i])) size[std::clamp((int)((top_of(&r.floor[9 * i]) - lo) / high * slots), 0, slots - 1)] += area_of(&r.floor[9 * i]);
    from[0] = kLeast;
    for (int s = 1; s < steps; s++) {
        int best = s * kSlots;
        for (int d = 1; d <= kSlots / 2 - 1; d++) {
            if (size[s * kSlots - d] < size[best]) best = s * kSlots - d;
            if (size[s * kSlots + d] < size[best]) best = s * kSlots + d;
        }
        const float at = lo + high * (best + .5f) / slots, cut = std::floor(2 * at - .84f + .5f) / 2 + .42f;
        double between = 0;
        for (size_t i = 0; i < r.kinds.size(); i++) {
            const float* f = &r.floor[9 * i];
            if (ground(r.kinds[i]) && slope_of(f) < kFlat && top_of(f) >= std::min(at, cut) && top_of(f) < std::max(at, cut)) between += area_of(f);
        }
        from[s] = between < 2 ? cut : at;
    }
    return from;
}

class Drawing {
public:
    Drawing(Raster& to, const Ground& room, const RoomPlan& plan, const Tones& tones, float unit, bool side) : to_(to), room_(room), plan_(plan), tones_(tones), unit_(unit), side_(side) {}

    void floor(const std::vector<uint8_t>* fate, uint32_t which);
    void add(Outline& shape, size_t face) const {
        const float* f = &room_.floor[9 * face];
        Hull h;
        for (int k = 0; k < 3; k++) h.x[k] = plan_.px(f[3 * k]), h.y[k] = plan_.py(f[3 * k + 2]);
        shape.push_back(h);
    }

private:
    void fill(const Outline& shape, uint32_t colour, float edge, bool raised = false, float down = 0) {
        const Mask m = to_.mask(shape, edge / 2, down);
        if (raised) to_.shadow(m, 2, 4, 4, 0x80281408);
        to_.fill(m, pale_ ? mix(colour, kPaper, 160 / 255.0f) : colour);
    }

    Raster& to_;
    const Ground& room_;
    const RoomPlan& plan_;
    const Tones& tones_;
    const float unit_;
    const bool side_;
    bool pale_ = false;
};

void Drawing::floor(const std::vector<uint8_t>* fate, uint32_t which) {
    pale_ = which == 1u << Storeys::Other;
    const bool plain = fate && std::popcount(which) == 1;
    struct Layer { Outline liquids[kAreaKinds], grounds, kinds[kAreaKinds], blocks, ramps; };
    std::vector<Layer> layers(kSteps);
    const size_t n = room_.kinds.size();
    float lo = kMost, hi = kLeast;
    for (size_t i = 0; i < n; i++) {
        if (!ground(room_.kinds[i])) continue;
        lo = std::min(lo, top_of(&room_.floor[9 * i]));
        hi = std::max(hi, top_of(&room_.floor[9 * i]));
    }
    const std::vector<float> from = heights(room_, lo, std::max(3.0f, hi - lo), kSteps);
    for (size_t i = 0; i < n; i++) {
        if (fate && !(which >> (*fate)[i] & 1)) continue;
        const float* f = &room_.floor[9 * i];
        int s = side_ ? kSteps / 2 : kSteps - 1;
        while (!side_ && s > 0 && top_of(f) < from[s]) s--;
        const AreaKind k = room_.kinds[i];
        if (k == Obstacle) add(layers[s].blocks, i);
        else if (liquid(k)) add(layers[s].liquids[k], i);
        else {
            add(layers[s].grounds, i);
            if (k != Floor) add(layers[s].kinds[k], i);
            for (int up = s; !side_ && slope_of(f) >= kFlat && up < std::min(kSteps, s + 2); up++) add(layers[up].ramps, i);
        }
    }
    const uint32_t block = mix(tones_[2], kPaper, .3f), dark = mix(tones_[2], 0, .35f), rim = mix(block, kPaper, .55f);
    for (int s = 0; s < kSteps; s++) {
        const Layer& l = layers[s];
        const uint32_t floor = mix(tones_[0], tones_[1], s / (float)(kSteps - 1));
        for (int k = 0; k < kAreaKinds; k++)
            if (!l.liquids[k].empty()) fill(l.liquids[k], tone((AreaKind)k, floor), 1);
        if (!l.grounds.empty()) {
            if (!l.ramps.empty()) to_.clip(to_.mask(l.ramps), true);
            fill(l.grounds, tones_[2], 3, !plain);
            if (!l.ramps.empty()) to_.unclip();
            fill(l.grounds, floor, 1);
            for (int k = 0; k < kAreaKinds; k++) {
                if (l.kinds[k].empty()) continue;
                to_.clip(to_.mask(l.grounds));
                fill(l.kinds[k], tones_[2], 3);
                fill(l.kinds[k], tone((AreaKind)k, floor), 1);
                to_.unclip();
            }
        }
        if (l.blocks.empty()) continue;
        if (side_) {
            fill(l.blocks, dark, 3);
            continue;
        }
        fill(l.blocks, dark, 3, !plain);
        for (float down = 6 * unit_; down > 0; down--) fill(l.blocks, dark, 3, false, down);
        fill(l.blocks, rim, 1);
        to_.clip(to_.mask(l.blocks));
        fill(l.blocks, block, 1, false, 2.5f * unit_);
        to_.unclip();
    }
}

}  // namespace

RoomPlan room_plan(const Ground& r, Rect e, const Storeys& storeys, int storey, const std::vector<uint8_t>* side, const Tones& tones, float w, float h, float unit, const std::vector<Stand>& stands) {
    constexpr float kPad = 15, kTop = 36, kMostTop = 0.4f;
    const float pad = kPad * unit, most = kLargestScale * unit + 1;
    float least = kNearest * unit;
    RoomPlan p;
    const float dx = std::max(1.0f, e.w), dz = std::max(1.0f, e.h);
    float fit = 0, top = kTop * unit;
    if (std::min(dx, dz) < kNarrow) least = std::max(least, std::min(most, kBand * unit / std::min(dx, dz)));
    // Above the ground there is room for the signs that stand on it: how much depends on the scale, and the scale on that.
    for (int i = 0; i < 4; i++) {
        fit = std::min({(w - 2 * pad) / dx, (h - pad - top) / dz, most});
        const float limit = std::min({(kLargest - 2 * pad) / dx, (kLargest - pad - top) / dz, std::sqrt(kPixels / dx / dz)});
        p.scale = least > fit * kScrolls ? std::max(fit, std::min(least, limit)) : fit;
        for (const Stand& s : stands) top = std::max(top, std::min(kMostTop * h, s.tall - (s.z - e.y) * p.scale));
    }
    const float bw = std::max(w, dx * p.scale + 2 * pad), bh = std::max(h, dz * p.scale + pad + top);
    p.x = e.x - (bw / p.scale - dx) / 2;
    p.z = e.y - (top + (bh - pad - top - dz * p.scale) / 2) / p.scale;
    p.storey = storey;
    Raster to((int)bw, (int)bh);
    Drawing d(to, r, p, tones, unit, side != nullptr);
    if (!side && storey == (int)storeys.cuts().size()) {
        d.floor(nullptr, 0);
        p.image = to.take();
        return p;
    }
    p.fate = side ? *side : storeys.fate(storey);
    d.floor(&p.fate, 1u << Storeys::Other);
    d.floor(&p.fate, 1u << Storeys::Own | 1u << Storeys::High | 1u << Storeys::Over);
    Outline over, below;
    for (size_t i = 0; i < p.fate.size(); i++) {
        if (p.fate[i] == Storeys::Over) d.add(over, i);
        if (p.fate[i] == Storeys::Own && ground(r.kinds[i])) d.add(below, i);
    }
    if (!over.empty()) {
        const Mask lower = to.mask(below);
        to.clip(to.mask(over));
        to.clip(lower);
        d.floor(&p.fate, 1u << Storeys::Own);
        to.fill(lower, kPaper, 0x40 / 255.0f);
        to.unclip();
        to.unclip();
    }
    p.image = to.take();
    return p;
}
RoomPlan small_plan(const Ground& r, Rect e, const Tones& tones, float w, float h, float unit) {
    const float pad = 4 * unit, dx = std::max(1.0f, e.w), dz = std::max(1.0f, e.h);
    RoomPlan p;
    p.scale = std::min({(w - 2 * pad) / dx, (h - 2 * pad) / dz, 4 * unit});
    p.x = e.x - pad / p.scale, p.z = e.y - pad / p.scale;
    Raster to((int)std::ceil(dx * p.scale + 2 * pad), (int)std::ceil(dz * p.scale + 2 * pad));
    Drawing(to, r, p, tones, 0.5f * unit, true).floor(nullptr, 0);
    p.image = to.take();
    return p;
}
void paint_ground(Raster& to, const Ground& r, float scale, float x, float z, const std::vector<uint8_t>* fate, const Tones& tones, float unit, bool side) {
    RoomPlan p;
    p.scale = scale, p.x = x, p.z = z;
    Drawing d(to, r, p, tones, unit, side);
    if (!fate) return d.floor(nullptr, 0);
    d.floor(fate, 1u << Storeys::Other), d.floor(fate, 1u << Storeys::Own | 1u << Storeys::High | 1u << Storeys::Over);
}



uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t out = 0;
    for (int k = 0; k < 24; k += 8) out |= (uint32_t)std::lround(lerp((float)(a >> k & 255), (float)(b >> k & 255), t)) << k;
    return out;
}

bool Ground::near(float x, float z) const {
    for (size_t i = 0; i < floor.size(); i += 9) {
        if (kinds[i / 9] == Obstacle) continue;
        float side = 0, edge = kMost;
        bool in = true;
        for (int k = 0; k < 3; k++) {
            const float *a = &floor[i + 3 * k], *b = &floor[i + 3 * ((k + 1) % 3)];
            const float ex = b[0] - a[0], ez = b[2] - a[2], px = x - a[0], pz = z - a[2], turn = ex * pz - ez * px;
            if (k == 0) side = turn;
            in &= turn * side >= 0;
            const float t = std::clamp((px * ex + pz * ez) / std::max(1e-6f, ex * ex + ez * ez), 0.0f, 1.0f);
            edge = std::min(edge, (px - t * ex) * (px - t * ex) + (pz - t * ez) * (pz - t * ez));
        }
        if (in || edge < kReach * kReach) return true;
    }
    return false;
}

Storeys::Storeys(const Ground& r) : kinds_(r.kinds) {
    constexpr float kObstacleUp = 3.4f;
    const std::vector<float>& f = r.floor;
    base_.resize(kinds_.size());
    Extent e;
    for (size_t i = 0; i < base_.size(); i++) {
        base_[i] = std::min({f[9 * i + 1], f[9 * i + 4], f[9 * i + 7]}) - (kinds_[i] == Obstacle ? kObstacleUp : 0);
        for (int k = 0; k < 9 && !liquid(kinds_[i]); k += 3) e.reach(f[9 * i + k], f[9 * i + k + 2], 0);
    }
    x0_ = e.left;
    z0_ = e.top;
    w_ = e.left > e.right ? 0 : (int)(e.right - e.left) + 1;
    d_ = e.left > e.right ? 0 : (int)(e.bottom - e.top) + 1;
    first_.assign((size_t)w_ * d_ + 1, 0);
    struct Hit {
        int cell, face;
        float y;
    };
    std::vector<Hit> hits;
    for (size_t i = 0; i < base_.size(); i++) {
        if (liquid(kinds_[i])) continue;
        const float* t = &f[9 * i];
        const float ax = t[0] - x0_, az = t[2] - z0_, bx = t[3] - x0_, bz = t[5] - z0_, cx = t[6] - x0_, cz = t[8] - z0_;
        const float all = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
        const int left = (int)std::min({ax, bx, cx}), right = (int)std::max({ax, bx, cx}), up = (int)std::min({az, bz, cz}), down = (int)std::max({az, bz, cz});
        const size_t before = hits.size();
        for (int j = up; j <= down && all != 0; j++)
            for (int k = left; k <= right; k++) {
                const float px = k + .5f - ax, pz = j + .5f - az, v = (px * (cz - az) - pz * (cx - ax)) / all, s = ((bx - ax) * pz - (bz - az) * px) / all;
                if (v < 0 || s < 0 || v + s > 1) continue;
                hits.push_back({j * w_ + k, (int)i, t[1] + v * (t[4] - t[1]) + s * (t[7] - t[1]) - (kinds_[i] == Obstacle ? kObstacleUp : 0)});
            }
        if (hits.size() == before) hits.push_back({(int)((az + bz + cz) / 3) * w_ + (int)((ax + bx + cx) / 3), (int)i, base_[i]});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.cell != b.cell ? a.cell < b.cell : a.y < b.y; });
    for (const Hit& h : hits) {
        first_[h.cell + 1]++;
        face_.push_back(h.face);
        high_.push_back(h.y);
    }
    for (int c = 0; c < w_ * d_; c++) first_[c + 1] += first_[c];
    for (int c = 0; c < w_ * d_; c++) floors_ += next(c, first_[c]) < first_[c + 1];
    divide();
}

int Storeys::next(int c, int e) const {
    while (e < first_[c + 1] && !ground(kinds_[face_[e]])) e++;
    return e;
}

constexpr float kGap = 6, kClear = 1.5f, kFine = .5f;

void Storeys::divide() {
    constexpr int kFewest = 25;
    constexpr size_t kMany = 6;
    if (high_.empty()) return;
    const auto [low, high] = std::minmax_element(high_.begin(), high_.end());
    const float lo = *low, hi = *high;
    const int bins = (int)((hi - lo) / kFine) + 2;
    std::vector<float> level(bins);
    for (const float y : high_)
        for (int b = std::max(0, (int)((y - lo - kSlack) / kFine)); b <= std::min((float)(bins - 1), (y - lo + kSlack) / kFine); b++) level[b] += .25f;
    while (cuts_.size() < kMany) {
        std::vector<int> over(bins + 1);
        for (int c = 0; c < w_ * d_; c++) {
            int e = next(c, first_[c]);
            for (int o; (o = next(c, std::min(e + 1, first_[c + 1]))) < first_[c + 1]; e = o) {
                if (high_[o] - high_[e] <= kGap) continue;
                if (std::any_of(cuts_.begin(), cuts_.end(), [&](float y) { return y > high_[e] && y < high_[o]; })) continue;
                over[(int)std::ceil((high_[e] + kClear - lo) / kFine)]++;
                over[(int)((high_[o] - kClear - lo) / kFine) + 1]--;
            }
        }
        int from = -1, to = -1;
        float best = kLeast;
        for (int b = 0, now = 0; b < bins; b++) {
            now += over[b];
            const float worth = now - level[b];
            if (now < kFewest || worth < best) continue;
            if (worth > best) from = b;
            else if (to != b - 1) continue;
            best = worth;
            to = b;
        }
        if (from < 0) return;
        cuts_.push_back(lo + (from + to) / 2.0f * kFine);
        std::sort(cuts_.begin(), cuts_.end());
    }
}

int Storeys::under(float x, float y, float z) const {
    const int cx = (int)std::floor(x - x0_), cz = (int)std::floor(z - z0_);
    for (int far = 0; far < 3; far++) {
        int best = -1;
        for (int j = std::max(0, cz - far); j <= std::min(d_ - 1, cz + far); j++)
            for (int k = std::max(0, cx - far); k <= std::min(w_ - 1, cx + far); k++) {
                if (std::max(std::abs(j - cz), std::abs(k - cx)) != far) continue;
                const int c = j * w_ + k;
                for (int e = next(c, first_[c]); e < first_[c + 1] && high_[e] <= y + kClear; e = next(c, e + 1))
                    if (best < 0 || high_[e] > high_[best]) best = e;
            }
        if (best >= 0) return best;
    }
    return -1;
}

int Storeys::storey(float x, float y, float z, int was, float slack) const {
    if (cuts_.empty()) return 0;
    const int e = under(x, y, z), n = (int)cuts_.size();
    int k = std::min(was, n);
    const float at = e < 0 || y - high_[e] > kInAir ? y : high_[e];
    while (k < n && at > cuts_[k] + slack) k++;
    while (k > 0 && at < cuts_[k - 1] - slack) k--;
    return k;
}

bool Storeys::hides(const RoomPlan& p, float x, float y, float z) const {
    if (cuts_.empty()) return false;
    const int e = under(x, y, z);
    if (e < 0) return false;
    const auto fate = [&](int i) { return p.fate.empty() ? (uint8_t)Own : p.fate[face_[i]]; };
    if (fate(e) != Own) return fate(e) != High;
    const int c = (int)(std::upper_bound(first_.begin(), first_.end(), e) - first_.begin()) - 1;
    for (int o = next(c, e + 1); o < first_[c + 1]; o = next(c, o + 1))
        if (high_[o] - high_[e] > kGap && fate(o) == Own) return true;
    return false;
}

std::vector<uint8_t> Storeys::fate(int k) const {
    constexpr float kStep = 2.6f, kShare = .3f;
    const size_t n = base_.size();
    std::vector<int> part(n), size(n), over(n);
    std::vector<uint8_t> fate(n), covers(n);
    for (size_t i = 0; i < n; i++) part[i] = (int)i;
    const auto root = [&](int i) {
        while (part[i] != i) i = part[i] = part[part[i]];
        return i;
    };
    const float cut = cuts_[k];
    for (int j = 0; j < d_; j++)
        for (int i = 0; i < w_; i++) {
            const int c = j * w_ + i;
            for (int e = first_[c]; e < first_[c + 1]; e++) {
                if (base_[face_[e]] <= cut) continue;
                for (int near = 0; near < 3; near++) {
                    if ((near == 1 && i + 1 == w_) || (near == 2 && j + 1 == d_)) continue;
                    const int o = near == 0 ? c : near == 1 ? c + 1 : c + w_;
                    for (int q = first_[o]; q < first_[o + 1]; q++)
                        if (base_[face_[q]] > cut && std::fabs(high_[q] - high_[e]) < kStep) part[root(face_[q])] = root(face_[e]);
                }
            }
        }
    for (int c = 0; c < w_ * d_; c++) {
        float below = kMost;
        for (int e = next(c, first_[c]); e < first_[c + 1]; e = next(c, e + 1)) {
            const int t = face_[e];
            if (base_[t] <= cut) {
                below = std::min(below, high_[e]);
                continue;
            }
            const int all = root(t);
            size[all]++;
            if (high_[e] - below <= kGap) continue;
            over[all]++;
            covers[t] = 1;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (base_[i] <= cut || liquid(kinds_[i])) continue;
        const int all = root((int)i);
        fate[i] = over[all] > kShare * size[all] ? Other : covers[i] ? Over : High;
    }
    return fate;
}

Rect extent(const Ground& r) {
    Extent e;
    for (size_t i = 0; i + 2 < r.floor.size(); i += 3)
        if (const AreaKind k = r.kinds[i / 9]; !liquid(k) && k != Obstacle) e.reach(r.floor[i], r.floor[i + 2], 0);
    return e.left > e.right ? Rect{} : Rect{e.left, e.top, e.right - e.left, e.bottom - e.top};
}

}  // namespace hud
