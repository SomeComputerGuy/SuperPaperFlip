#include "plates.h"

#include <algorithm>
#include <cmath>

#include "assets.h"
#include "raster.h"

namespace ui {
namespace {

constexpr float kReadable = 0.8f;

class JavaRandom {
public:
    explicit JavaRandom(uint64_t seed) : seed_((seed ^ 0x5DEECE66DULL) & kMask) {}
    float next() {
        seed_ = (seed_ * 0x5DEECE66DULL + 0xB) & kMask;
        return (float)(seed_ >> 24) / (float)(1 << 24);
    }

private:
    static constexpr uint64_t kMask = (1ULL << 48) - 1;
    uint64_t seed_;
};

using Points = std::vector<std::pair<float, float>>;

Points torn(Rect r, float step, float jitter, uint64_t seed) {
    JavaRandom random(seed);
    const auto off = [&] { return (random.next() - 0.5f) * jitter; };
    Points p = {{r.x, r.y}};
    for (float x = r.x + step; x < r.right(); x += step) p.push_back({x, r.y + off()});
    p.push_back({r.right(), r.y});
    for (float y = r.y + step; y < r.bottom(); y += step) p.push_back({r.right() + off(), y});
    p.push_back({r.right(), r.bottom()});
    for (float x = r.right() - step; x > r.x; x -= step) p.push_back({x, r.bottom() + off()});
    p.push_back({r.x, r.bottom()});
    for (float y = r.bottom() - step; y > r.y; y -= step) p.push_back({r.x + off(), y});
    return p;
}

Shape filled(const Points& p, Rect r) {
    Shape s;
    for (size_t i = 0; i < p.size(); i++) {
        const auto &a = p[i], &b = p[(i + 1) % p.size()];
        s.push_back({{a.first, b.first, r.cx()}, {a.second, b.second, r.cy()}});
    }
    return s;
}

Shape outline(const Points& p) {
    Shape s;
    for (size_t i = 0; i < p.size(); i++) {
        const auto &a = p[i], &b = p[(i + 1) % p.size()];
        s.push_back({{a.first, b.first, b.first}, {a.second, b.second, b.second}});
    }
    return s;
}

ImagePtr parchment(int w, int h, float d) {
    constexpr uint32_t kFringe = 0xA9DDF0, kEdge = 0xD8D1B4;
    constexpr float kTop[] = {0xED, 0xEA, 0xD7}, kBottom[] = {0xE4, 0xE0, 0xCA};
    const Rect outer{0, 0, (float)w, (float)h}, inner = outer.inset(7 * d, 7 * d);
    Raster r(w, h);
    r.fill(r.mask(filled(torn(outer, 16 * d, 6 * d, 1), outer)), kFringe);
    const Points edge = torn(inner, 16 * d, 5 * d, 2);
    const Mask paper = r.mask(filled(edge, inner));
    for (int y = paper.y; y < paper.y + paper.h; y++) {
        const float t = std::clamp((y + 0.5f - inner.y) / inner.h, 0.0f, 1.0f);
        for (int x = paper.x; x < paper.x + paper.w; x++) {
            const int a = paper.at(x, y);
            if (!a) continue;
            uint8_t* p = r.at(x, y);
            for (int c = 0; c < 3; c++) p[c] = (uint8_t)std::lround(((kTop[c] + (kBottom[c] - kTop[c]) * t) * a + p[c] * (255 - a)) / 255);
            p[3] = (uint8_t)std::max<int>(p[3], a);
        }
    }
    r.fill(r.mask(outline(edge), 0.75f * d), kEdge);
    return r.take();
}

void upright(Canvas& c, const ImagePtr& i, Rect to) {
    if (!i) return;
    const float w = (float)i->w, h = (float)i->h, cap = w * 180 / 364, end = std::min(cap * to.w / w, to.h / 2);
    c.image(i, {0, 0, w, cap}, {to.x, to.y, to.w, end});
    c.image(i, {0, cap, w, h - 2 * cap}, {to.x, to.y + end, to.w, to.h - 2 * end});
    c.image(i, {0, h - cap, w, cap}, {to.x, to.bottom() - end, to.w, end});
}

}  // namespace

int Targets::at(float x, float y) const {
    for (size_t i = 0; i < at_.size(); i++)
        if (at_[i].contains(x, y)) return (int)i;
    return -1;
}

int Targets::neighbour(int from, int dx, int dy) const {
    if (at_.empty()) return -1;
    if (from < 0 || from >= (int)at_.size() || at_[from].w <= 0) {
        for (size_t i = 0; i < at_.size(); i++)
            if (at_[i].w > 0) return (int)i;
        return -1;
    }
    int best = from;
    const float aside = dx ? 4 : 2;
    constexpr float kOtherRow = 1e6f;  // left and right stay in the row as long as it has something there
    float nearest = 1e9f;
    for (size_t i = 0; i < at_.size(); i++) {
        if (at_[i].w <= 0) continue;
        const float x = at_[i].cx() - at_[from].cx(), y = at_[i].cy() - at_[from].cy(), along = x * dx + y * dy, across = std::abs(x * dy) + std::abs(y * dx);
        const float way = along + aside * across + (dx && across > std::max(at_[i].h, at_[from].h) / 2 ? kOtherRow : 0);
        if (along > 1 && way < nearest) {
            nearest = way;
            best = (int)i;
        }
    }
    return best;
}

int Targets::next(int from, int way) const {
    const int n = (int)at_.size();
    for (int i = 1; i <= n; i++) {
        const int to = ((from < 0 && way < 0 ? 0 : from) + way * i + n * 2) % n;
        if (at_[to].w > 0) return to;
    }
    return -1;
}

ButtonGrid button_grid(const std::vector<float>& texts, const std::vector<float>& pads, int most, float room, float tall, float gap) {
    ButtonGrid g;
    const int n = (int)texts.size();
    std::vector<std::pair<int, int>> rows;
    for (int from = 0, to; from < n; from = to) {
        float used = 0;
        for (to = from; to < n && to - from < most; to++) {
            const float need = (to > from ? gap : 0) + pads[to] + texts[to] * kReadable;
            if (to > from && used + need > room) break;
            used += need;
        }
        rows.push_back({from, to});
    }
    int columns = 1;
    for (const auto& [from, to] : rows) columns = std::max(columns, to - from);
    g.at.resize(n);
    float y = 0;
    for (const auto& [from, to] : rows) {
        const float cell = (room - gap * (float)(columns - 1)) / (float)columns;
        float text = 0, pad = 0, all = gap * (float)(to - from - 1);
        bool even = true;
        for (int i = from; i < to; i++) {
            even &= pads[i] + texts[i] <= cell;
            text += texts[i];
            pad += pads[i];
        }
        const float spare = room - all - pad;
        const auto width = [&](int i) { return even || text <= 0 ? cell : pads[i] + texts[i] * spare / text; };
        for (int i = from; i < to; i++) all += width(i);
        float x = (room - all) / 2;
        for (int i = from; i < to; i++) {
            const float w = width(i), wide = texts[i] > 0 ? w : std::min(w, pads[i]);
            g.at[i] = {x + (w - wide) / 2, y, wide, tall};
            if (texts[i] > 0) g.scale = std::min(g.scale, (w - pads[i]) / texts[i]);
            x += w + gap;
        }
        y += tall + gap;
    }
    g.height = std::max(0.0f, y - gap);
    return g;
}

void Parchment::draw(Canvas& c, Rect to, float d) {
    const int w = std::max(1, (int)std::lround(to.w)), h = std::max(1, (int)std::lround(to.h));
    if (!image_ || image_->w != w || image_->h != h || d_ != d) image_ = parchment(w, h, d);
    d_ = d;
    c.image(image_, {std::round(to.x), std::round(to.y), (float)w, (float)h});
}

void green_plate(Canvas& c, Rect b, float d) {
    const float s = 10 * d, e = 1.5f * d;
    c.polygon({{b.x + s - e, b.y - e}, {b.right() + 2 * e, b.y - e}, {b.right() - s + e, b.bottom() + e}, {b.x - 2 * e, b.bottom() + e}}, 0xCCFFFFFF);
    const Rect in = b.inset(e, e);
    constexpr int kSteps = 16;
    for (int i = 0; i < kSteps; i++) {
        const float t0 = (float)i / kSteps, t1 = (float)(i + 1) / kSteps;
        Color mix = 0xFF;
        for (int shift = 16; shift >= 0; shift -= 8) mix = mix << 8 | (Color)std::lround((0xB4EA86 >> shift & 255) * (1 - t0) + (0x5DBA42 >> shift & 255) * t0);
        const auto left = [&](float t) { return in.x + s * (1 - t); };
        const auto right = [&](float t) { return in.right() - s * t; };
        const float y0 = in.y + in.h * t0, y1 = in.y + in.h * t1;
        c.polygon({{left(t0), y0}, {right(t0), y0}, {right(t1), y1}, {left(t1), y1}}, mix);
    }
}

void ring(Canvas& c, Rect r, float radius, float wide, Color color) {
    constexpr int kSteps = 8;
    std::vector<std::pair<float, float>> out, in;
    for (int corner = 0; corner < 4; corner++) {
        const float x = corner == 0 || corner == 3 ? r.right() - radius : r.x + radius, y = corner < 2 ? r.bottom() - radius : r.y + radius;
        for (int i = 0; i <= kSteps; i++) {
            const float a = ((float)corner + (float)i / kSteps) * 1.5707963f;
            out.push_back({x + radius * std::cos(a), y + radius * std::sin(a)});
            in.push_back({x + (radius - wide) * std::cos(a), y + (radius - wide) * std::sin(a)});
        }
    }
    for (size_t i = 0, n = out.size(); i < n; i++) c.polygon({out[i], out[(i + 1) % n], in[(i + 1) % n], in[i]}, color);
}

Color faded(Color c, float a) { return (c & 0xFFFFFF) | (Color)std::lround((c >> 24) * a) << 24; }

void art_button(Canvas& c, const Button& b, Rect to, float size, float d, bool focused, bool down, float dim, Color tint) {
    constexpr Color kOnMain = 0xFF0B1A0B;
    if (b.picture) return c.image(picture(b.picture), to, down ? kPictureDown : focused ? kPictureChosen : kWhite);
    const bool red = b.look == Button::Red;
    const char* name = down ? (red ? "setup_btn_red_pressed.9.png" : "setup_btn_pressed.9.png") : focused ? "setup_btn_selected.9.png"
                       : red ? "setup_btn_red.9.png" : b.look == Button::Main ? "setup_btn_main.9.png" : "setup_btn_normal.9.png";
    const NinePatch patch = nine_patch(name);
    if (!patch.image) return;
    c.nine(patch, to, to.h / patch.image->h, faded(tint, dim));
    const std::u32string t = wide(b.text);
    centred(c, t, kGame, to.inset(14 * d, 0), size * font(kGame, t).height(1), faded(!down && (focused || (b.look == Button::Main && !red)) ? kOnMain : kWhite, dim), 0);
}

void music_button(Canvas& c, Rect to, bool on, Color tint, const ImagePtr& cross) {
    constexpr float kCross = 0.55f;
    c.image(on ? picture("setup_music.png") : grey_picture("setup_music.png"), to, tint);
    const float wide = to.w * kCross;
    if (!on && cross) c.image(cross, {to.right() - wide, to.bottom() - wide, wide, wide});
}

void centred(Canvas& c, const std::u32string& t, Face face, Rect in, float cell, Color fill, Color edge, int style) {
    const Font& f = font(face, t);
    float size = cell / f.height(1);
    const float w = f.width(t, size);
    if (w > in.w && w > 0) size *= in.w / w;
    f.draw(c, t, in.cx() - f.width(t, size) / 2, in.cy() - f.height(size) / 2, size, fill, edge ? edge : fill, style);
}

// Four corners round what is selected. They breathe a little, so that they are found at once from the sofa.
void selection_mark(Canvas& c, Rect to, float d) {
    const Rect r = to.inset(-8 * d, -5 * d);
    const float size = (r.w < 2 * r.h ? 0.7f * r.h : std::min(r.h, r.w / 3)) * 0.42f, rim = 0.09f * size;
    for (const float less : {0.0f, rim}) {
        const float thick = 0.4f * size - 2 * less, length = size - 2 * less;
        for (int i = 0; i < 4; i++) {
            const bool right = i & 1, low = i & 2;
            const float x = right ? r.right() - less : r.x + less, y = low ? r.bottom() - less : r.y + less;
            const Color colour = less > 0 ? 0xFFF0C850 : 0xFF0B1A0B;
            c.round({right ? x - length : x, low ? y - thick : y, length, thick}, thick / 2, colour);
            c.round({right ? x - thick : x, low ? y - length : y, thick, length}, thick / 2, colour);
        }
    }
}

void scroll_bar(Canvas& c, Rect view, float content, float scroll, float unit) {
    if (content <= view.h) return;
    const float bar = 7 * unit, long_side = view.h - 4 * unit;
    const Rect track{view.right() - bar - 2 * unit, view.y + 2 * unit, bar, long_side};
    upright(c, picture("scroll_track.png"), track);
    const float thumb = std::max(40 * unit, long_side * view.h / content);
    upright(c, picture("scroll_thumb.png"), {track.x, track.y + (long_side - thumb) * scroll / (content - view.h), bar, thumb});
}

}  // namespace ui
