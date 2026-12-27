#include "setup_page.h"

#include <algorithm>
#include <cmath>

#include "assets.h"
#include "font.h"

namespace ui {
namespace {

constexpr float kImageW = 1920, kImageH = 1080, kTitleL = 578, kTitleT = 86, kTitleR = 1342, kTitleB = 412, kFreeL = 470, kFreeR = 1450, kMargin = 0.04f;
constexpr float kReferenceW = 832, kReferenceH = 468, kSp = 0.85f;
constexpr float kCard = 560, kEdge = 12, kGap = 8, kRowGap = 10, kButton = 52, kCancel = 46, kLeastCancel = 130, kLeastCard = 360, kHead = 530, kDash = 600, kBarArt = 4016, kCardArt = kReferenceH / 1080, kSmallest = 0.6f, kBar = 380;
constexpr float kPadX = 24, kPadY = 16, kStrip = 46, kStripPad = 40, kPaperText = 17, kStopWide = 190, kStop = 48, kIcon = 100 / 1080.0f * kReferenceH, kGlide = 0.25f, kCross = 0.55f;
constexpr Color kInk = 0xFF2E3D47, kPaperInk = 0xFF2B2E24, kProblem = 0xFFB3261E;

struct Banner {
    float scale, x, y;
};

Banner at(float s, float fl, float ft, float fr, float fb, float w, float h) {
    return {s, w > kImageW * s ? (w - kImageW * s) / 2 : std::clamp((fl + fr) / 2 - (kTitleL + kTitleR) / 2 * s, w - kImageW * s, 0.0f),
            h > kImageH * s ? 0 : std::clamp((ft + fb) / 2 - (kTitleT + kTitleB) / 2 * s, h - kImageH * s, 0.0f)};
}

Banner place(float w, float h) {
    const float fl = w * kMargin, ft = h * kMargin, fr = w - fl, fb = h - ft, cover = std::max(w / kImageW, h / kImageH);
    for (float s = cover; s <= cover * 4; s *= 1.005f) {
        const Banner b = at(s, fl, ft, fr, fb, w, h);
        if (kTitleL * s + b.x >= fl && kTitleR * s + b.x <= fr && kTitleT * s + b.y >= ft && kTitleB * s + b.y <= fb) return b;
    }
    return at(std::min((fr - fl) / (kTitleR - kTitleL), (fb - ft) / (kTitleB - kTitleT)), fl, ft, fr, fb, w, h);
}

std::vector<std::u32string> fit(const std::string& s, Face face, float& size, float room, float tall) {
    const std::u32string text = wide(s);
    const Font& f = font(face, text);
    const float full = size;
    std::vector<std::u32string> out = wrap(f, text, size, room);
    while (size > full * kSmallest && (float)out.size() * f.height(size) > tall) out = wrap(f, text, size -= full * 0.03f, room);
    return out;
}

float width_of(const std::string& s, Face face, float size) {
    const std::u32string t = wide(s);
    return font(face, t).width(t, size);
}

void line(Canvas& c, const std::u32string& t, Face face, Rect in, float size, Color color, float align) {
    const Font& f = font(face, t);
    const float w = f.width(t, size);
    if (w > in.w && w > 0) size *= in.w / w;
    f.draw(c, t, in.x + (in.w - f.width(t, size)) * align, in.y + (in.h - f.height(size)) / 2, size, color, color, 0);
}

// Without its head, for which it returns the middle.
std::pair<float, float> bar(Canvas& c, Rect to, float done) {
    constexpr float kTrackW = 3616, kTrackH = 452, kPadX = 200, kL = 268, kR = 3348, kT = 158, kB = 294;
    constexpr float kFillW = 1808, kFillH = 226, kBodyL = 55, kBodyR = 1753, kBodyT = 58, kBodyB = 168, kCap = 120, kInset = 1;
    const float s = to.w / (kTrackW + 2 * kPadX), top = (kHead - kTrackH) / 2, middle = top + (kT + kB) / 2;
    const auto rect = [&](float x0, float y0, float x1, float y1) { return Rect{to.x + x0 * s, to.y + y0 * s, (x1 - x0) * s, (y1 - y0) * s}; };
    const float edge = kPadX + kL + (kR - kL) * std::clamp(done, 0.0f, 1.0f);
    c.image(picture("progress_track.png"), rect(kPadX, top, kPadX + kTrackW, top + kTrackH));
    const float k = (kB - kT) * kInset / (kBodyB - kBodyT), y0 = middle - (kBodyT + kBodyB) / 2 * k, y1 = y0 + kFillH * k;
    const float x0 = kPadX + kL + (kB - kT) * (1 - kInset) / 2 - kBodyL * k;
    if (edge > x0 + kBodyL * k) {
        const float cap = std::min(kCap * k, (edge - x0) / 2), cx = x0 + cap, m = (edge - cx) / (kBodyR - kCap);
        const ImagePtr fill = picture("progress_fill.png");
        c.push_clip(rect(kPadX + kL, top + kT, kPadX + kR, top + kB));
        c.image(fill, {0, 0, kCap, kFillH}, rect(x0, y0, cx, y1));
        c.image(fill, {kCap, 0, kFillW - kCap, kFillH}, rect(cx, y0, cx + (kFillW - kCap) * m, y1));
        c.pop_clip();
    }
    return {to.x + edge * s, to.y + middle * s};
}

}  // namespace

void SetupView::corner(Canvas& c, Rect to, ImagePtr image) {
    const int target = (int)at_.size();
    c.image(std::move(image), to, target == focus && target == pressed ? 0xFF9A9A9A : kWhite);
    at_.push_back(to);
}

void SetupView::draw(Canvas& c, const SetupPage& p, float seconds) {
    const float d = std::max(0.25f, std::min(c.width() / kReferenceW, c.height() / kReferenceH)), size = kIcon * d, m = kEdge * d;
    at_.assign(p.buttons.size(), {});
    info_ = !p.info.empty(), music_ = p.music != SetupPage::None;
    left_ = music_ ? Rect{m, m, size, size} : Rect{};
    right_ = info_ ? Rect{c.width() - m - size, m, size, size} : Rect{};
    banner(c, p, d, seconds);
    if (music_) {
        corner(c, left_, p.music == SetupPage::On ? picture("setup_music.png") : grey_picture("setup_music.png"));
        if (p.music == SetupPage::Off && scene_ && scene_->cross().w) {
            const float wide = left_.w * kCross;
            c.image(scene_image(scene_->cross()), {left_.right() - wide, left_.bottom() - wide, wide, wide});
        }
    }
    if (info_) corner(c, right_, picture("setup_info.png"));
    if (focus >= 0 && focus < (int)at_.size() && at_[focus].w > 0) selection_mark(c, at_[focus], d);
    if (scene_) {
        scene_->front(sprites_, corners_);
        sprites(c);
    }
}

void SetupView::set_scene(std::unique_ptr<art::Scene> scene) {
    scene_ = std::move(scene);
    images_.clear();
    if (scene_ && !scene_->lettering().empty()) use_game_font(scene_->lettering());
}

ImagePtr SetupView::scene_image(const art::Picture& p) {
    ImagePtr& image = images_[p.id];
    const auto* from = (const uint8_t*)p.pixels.data();
    if (!image) image = Image::straight(p.w, p.h, {from, from + p.pixels.size() * 4});
    return image;
}

void SetupView::sprites(Canvas& c) {
    for (const art::Sprite& s : sprites_) {
        ImagePtr image = scene_image(*s.picture);
        if (!s.count) {
            c.turned(std::move(image), s.x, s.y, s.w, s.h, s.degrees, (Color)std::lround(255 * s.alpha) << 24 | 0xFFFFFF);
            continue;
        }
        mesh_.clear();
        for (int i = s.from; i < s.from + s.count; i++) {
            const art::Corner& k = corners_[(size_t)i];
            mesh_.push_back({k.x, k.y, k.u / (float)image->w, k.v / (float)image->h, (k.colour & 0xFF00FF00) | (k.colour & 0xFF) << 16 | (k.colour >> 16 & 0xFF)});
        }
        c.mesh(std::move(image), mesh_, s.adds);
    }
}

void SetupView::draw_scene(Canvas& c, float card_wide, float card_tall, float seconds) {
    std::vector<art::Place> taken;
    for (const Rect& r : {left_, right_})
        if (r.w > 0) taken.push_back({r.x, r.y, r.w, r.h});
    scene_->place(c.width(), c.height(), std::min(c.width(), c.height()), taken, card_wide, card_tall);
    scene_->draw(seconds, sprites_, corners_);
    for (const int id : scene_->gone()) images_.erase(id);
    sprites(c);
}

void SetupView::banner(Canvas& c, const SetupPage& p, float d, float seconds) {
    const float w = c.width(), h = c.height();
    const Banner b = place(w, h);
    c.fill({0, 0, w, h}, 0xFF069E9A);
    if (!scene_) c.image(picture("setup_background.png"), {b.x, b.y, kImageW * b.scale, kImageH * b.scale});
    const float m = kEdge * d, l = std::max(m, kFreeL * b.scale + b.x), r = std::min(w - m, kFreeR * b.scale + b.x), top = std::max(m, kTitleB * b.scale + b.y);
    const float slot = std::min(r - l, kCard * d);
    box_ = {(l + r - slot) / 2, m, slot, h - 2 * m};
    if (!p.empty()) banner_card(c, p, {box_.x, top, slot, h - m - top}, d, seconds);
    else if (scene_) draw_scene(c, 0, 0, seconds);
}

void SetupView::banner_card(Canvas& c, const SetupPage& p, Rect area, float d, float seconds) {
    const NinePatch box = nine_patch("setup_box.9.png");
    if (!box.image) return;
    const float art = kCardArt * d, sp = d * kSp;
    const float il = box.content.x * art, it = box.content.y * art, ir = (box.image->w - box.content.right()) * art, ib = (box.image->h - box.content.bottom()) * art;
    const int n = (int)p.buttons.size();
    const bool works = p.done >= 0;
    const float room = area.w - il - ir;
    std::vector<float> texts, pads;
    float natural = 0;
    for (const Button& b : p.buttons) {
        texts.push_back(width_of(b.text, kGame, 17 * sp));
        pads.push_back(28 * d);
        natural = std::max(natural, texts.back() + pads.back());
    }
    float inner = room, text = 15 * sp;
    if (!works) inner = std::clamp(std::max((float)n * natural + kGap * d * (float)(n - 1), width_of(p.words, kGame, text) + 1), std::min(room, kLeastCard * d - il - ir), room);
    const ButtonGrid grid = works ? ButtonGrid{} : button_grid(texts, pads, std::max(1, n), inner, kButton * d, kGap * d);
    const float bar_wide = std::min(inner, kBar * d), bar_tall = bar_wide * kHead / kBarArt, status = p.status.empty() ? 0 : text * 1.6f;
    const float work = works ? bar_tall + (n || p.stopping ? (4 + kCancel) * d : 0) : 0;
    const float fixed = it + ib + status + work + grid.height + (n && !works && !p.words.empty() ? kRowGap * d : 0);
    const std::vector<std::u32string> words = p.words.empty() ? std::vector<std::u32string>() : fit(p.words, kGame, text, inner, area.h - fixed);
    const float line_tall = p.words.empty() ? 0 : font(kGame, words[0]).height(text), need = std::min(area.h, fixed + line_tall * (float)words.size());
    // no lower than that of the page before
    const float tall = scene_ && wide_ == c.width() && high_ == c.height() ? std::max(need, std::min(tall_, area.h)) : need;
    tall_ = tall, wide_ = c.width(), high_ = c.height();
    Rect at{area.cx() - (inner + il + ir) / 2, area.bottom() - tall, inner + il + ir, tall};
    if (scene_) {
        draw_scene(c, at.w, at.h, seconds);
        at.y = scene_->card_top();
    }
    c.nine(box, at, art);
    const Rect in{at.x + il, at.y + it, inner, tall - it - ib};
    float y = in.y;
    for (const std::u32string& l : words) {
        line(c, l, kGame, {in.x, y, in.w, line_tall}, text, p.problem ? kProblem : kInk, 0.5f);
        y += line_tall;
    }
    if (status > 0) {
        const float right = p.detail.empty() ? 0 : width_of(p.detail, kGame, text) + 12 * d;
        line(c, wide(p.status), kGame, {in.x, y, in.w - right, text * 1.5f}, text, kInk, 0);
        line(c, wide(p.detail), kGame, {in.right() - right, y, right, text * 1.5f}, text, kInk, 1);
        y += status;
    }
    if (works) {
        // the bar glides to where the work is; a new work starts at once
        if (level_ < 0 || p.done < level_) level_ = p.done;
        else level_ = p.done - (p.done - level_) * std::exp(-std::max(0.0f, seconds - level_at_) / kGlide);
        level_at_ = seconds;
        const auto [x, middle] = bar(c, {in.cx() - bar_wide / 2, y, bar_wide, bar_tall}, level_);
        const float unit = bar_wide / kBarArt;
        if (scene_ && scene_->has_dash()) {
            scene_->dash(seconds, x, middle, kDash * unit, sprites_, corners_);
            sprites(c);
        } else c.image(picture("progress_head.png"), {x - kHead * unit / 2, middle - kHead * unit / 2, kHead * unit, kHead * unit});
        if (p.buttons.empty()) return;
        const float wide = std::min(in.w, std::max(kLeastCancel * d, texts[0] * 15 / 17 + pads[0]));
        const Rect stop{in.cx() - wide / 2, y + bar_tall + 4 * d, wide, kCancel * d};
        if (!p.stopping) at_[0] = stop;
        return art_button(c, p.buttons[0], stop, 15 * sp, d, focus == 0, focus == 0 && pressed == 0, p.stopping ? 0.5f : 1);
    }
    if (!words.empty()) y += kRowGap * d;
    for (int i = 0; i < n; i++) {
        at_[i] = {in.x + grid.at[i].x, y + grid.at[i].y, grid.at[i].w, grid.at[i].h};
        art_button(c, p.buttons[i], at_[i], 17 * sp * grid.scale, d, focus == i, focus == i && pressed == i);
    }
}

}  // namespace ui
