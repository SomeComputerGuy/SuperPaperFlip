// SPDX-License-Identifier: MPL-2.0
// After Paint Splash's runtime/src/ui/setup_art.cpp.
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "heart.h"

namespace art {
namespace {

constexpr float kPi = 3.14159265f, kFps = 60, kGap = 24, kLeast = 60, kLogoTall = 0.36f, kLogoWide = 0.6f, kRowShare = 0.4f, kSpacing = 42, kBob = 4;
constexpr float kUpright = 1.15f, kUprightLogo = 0.95f, kLogoLeast = 0.92f, kUprightRow = 0.26f, kHeartsTall = 200, kPeekTall = 180, kPeekShare = 0.6f, kRowMore = 0.3f, kOverLogo = 0.3f, kUnderLogo = 0.35f;
constexpr float kSpeed = 168, kStop = 1.6f, kStopEvery = 7.5f, kFirstStop = 3;
constexpr float kPeekIn = 0.6f, kPeekHold = 2.6f, kPeek = 2 * kPeekIn + kPeekHold, kPeekEvery = 8, kPeekFirst = 2, kPeekGap = 14, kPeekScale = 1.49f, kPeekOut = 0.6f, kPeekRoom = 0.8f, kPeekLeastOut = 0.5f,
                kTilt = 10, kPeekLeast = 0.6f, kFigure = 180, kLow = 90;
constexpr float kMenuPeek = 225, kMenuPeekOut = 0.6f;  // how tall in the menu, at most
constexpr float kLate = 0.4f;  // what was not ready with the page fades in
// of the height, as on the game's title: a row of hills is 290 of 480 high and 344 wide, one of clouds 160 and 860
constexpr float kHillsTall = 290 / 480.0f, kHillsWide = 344 / 480.0f, kCloudsTall = 160 / 480.0f, kCloudsWide = 860 / 480.0f;

constexpr float kFirstPass = 3, kPass = 20, kAcross = 4.2f, kFlyLow = 0.3f, kFlyHigh = 0.65f, kSlope = 0.12f, kFlyBob = 10, kFlyer = 1.15f;
// He comes in one of three ways, in turn: his cape is closed and he opens it on his way; it is open all the way; he comes with
// it closed, stops, points into the page with his sceptre, opens the cape and flies on. The times are seconds of his flight.
constexpr float kOpensAt = 1.1f, kStopsAt = 1.4f, kBrakes = 0.5f, kStays = 1.7f, kPointsAt = kStopsAt + kBrakes / 2, kLowersAt = kPointsAt + kStays - 0.2f, kOpensLate = kLowersAt + 0.35f, kOpening = 0.35f;

// the little hearts that Count Bleck loses on his way: one after each kShed seconds while his cape is open, each there for kFloat
constexpr float kShed = 0.11f, kFloat = 5, kLittle = 30, kLittleMore = 22, kThrown = 55, kSink = 42, kSway = 16;

constexpr float kHeart = 120, kHeartShare = 0.34f, kHeartSpeed = 65, kHeartsApart = 1.5f, kEdge = 6, kClear = 16, kLogoGap = 25, kStep = 4, kRock = 8;

// the second screen, after Paint Splash's MenuLineup
constexpr float kAloneTop = 28, kAloneGap = 40, kAloneWide = 0.72f, kAloneFill = 0.62f, kAloneShift = 3.75f, kPixl = 105, kAloneHeart = 76;
// the same while the game runs: only the logo in a ring of Pixls and hearts, which barely move
constexpr float kRingPixl = 150, kRingHeart = 105, kRingEdge = 24, kRingCorner = 0.3f, kRingLogo = 0.9f, kSweep = 0.5f;
constexpr int kTogether = 4;  // each so many-th stop both rows stop at once

float stop_at(int n, float shift) { return kFirstStop + (float)n * kStopEvery + (n % kTogether == kTogether - 1 ? 0 : shift); }
int last_stop(float t, float shift) {
    int n = (int)std::floor((t - kFirstStop - shift) / kStopEvery);
    if (stop_at(n + 1, shift) <= t) n++;
    while (n >= 0 && stop_at(n, shift) > t) n--;
    return n;
}

// how long the row has walked by now
float walked(float t, float shift) {
    const int n = last_stop(t, shift);
    return n < 0 ? t : t - (float)n * kStop - std::min(kStop, t - stop_at(n, shift));
}

float half_wide(const Walker& f) { return (f.wide * std::cos(kTilt * kPi / 180) + f.tall * std::sin(kTilt * kPi / 180)) / 2; }

}  // namespace

bool Scene::ready() {
    if (backdrop_) return true;
    if (!(backdrop_ = studio_->backdrop())) return false;
    const Picture& p = backdrop_->logo;
    if (!p.w) return true;  // the menu shows none
    int first = p.w, last = 0, top = p.h;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++)
            if (p.pixels[(size_t)y * (size_t)p.w + (size_t)x] >> 24 > 128) first = std::min(first, x), last = std::max(last, x), top = std::min(top, y);
    logo_half_ = std::max((float)p.w / 2 - (float)first, (float)(last + 1) - (float)p.w / 2) / (float)p.w;
    logo_up_ = 0.5f - (float)top / (float)p.h;
    return true;
}

void Scene::place(float w, float h, float side, const std::vector<Place>& all, float card_wide, float card_tall) {
    std::vector<float> now = {w, h, side, card_wide, card_tall};
    for (const Place& p : all) now.insert(now.end(), {p.x, p.y, p.w, p.h});
    if (now == laid_) return;
    laid_ = std::move(now);
    w_ = w;
    h_ = h;
    menu_ = false;
    alone_ = false;
    above_.scale = 0;
    const float shape = (float)backdrop_->logo.w / (float)backdrop_->logo.h;
    const bool upright = h > kUpright * w;
    k_ = std::min(upright ? h : side, 1.5f * w) / 1080;
    const float gap = kGap * k_, least = kLeast * k_;
    std::vector<Place> taken[2];
    for (const Place& p : all) taken[0].push_back(p), taken[1].push_back({w - p.right(), p.y, p.w, p.h});
    float row, logo;
    if (upright) {
        float most = kUprightLogo * (card_wide > 0 ? card_wide : w) / (2 * logo_half_), top = gap;
        row = std::min(kFigureTall * k_, kUprightRow * std::max(0.0f, h - card_tall - 4 * gap));
        if (row < least) row = 0;
        for (const Place& p : taken[0])
            if (p.x < w / 2 && p.right() > w / 2 && p.y < h / 2) top = std::max(top, p.bottom() + gap);
        const float room = h - card_tall - row - top - (row > 0 ? 3 : 2) * gap;
        float more = 0;
        for (size_t i = 0; i <= taken[0].size(); i++) {
            const float full = most / shape;
            logo = std::min(room, std::max(kLogoLeast * full, std::min(full, room - kHeartsTall * k_)));
            if (logo < least) logo = 0;
            const float slack = std::max(0.0f, room - logo), hearts = std::min(slack, kHeartsTall * k_), peek = std::min(kPeekShare * (slack - hearts), kPeekTall * k_);
            more = kRowMore * std::min(row, slack - hearts - peek);
            const float rest = slack - hearts - peek - more, half = logo * shape * logo_half_ + gap;
            logo_middle_ = top + hearts + kOverLogo * rest + logo / 2;
            card_top_ = std::clamp(logo_middle_ + logo / 2 + gap + kUnderLogo * rest, 0.0f, std::max(0.0f, h - card_tall));
            for (const Place& p : taken[0])
                if (p.y < logo_middle_ + logo / 2 + gap && p.bottom() > logo_middle_ - logo / 2 - gap && p.x < w / 2 + half && p.right() > w / 2 - half)
                    most = std::min(most, std::max(0.0f, std::max(w / 2 - p.right(), p.x - w / 2) - gap) / logo_half_);
        }
        row += more;
        logo_wide_ = std::min(most, logo * shape);
    } else {
        const float spare = std::max(0.0f, h - card_tall - 4 * gap);
        row = std::min(kFigureTall * k_, kRowShare * spare);
        if (row < least) row = 0;
        logo = std::min({kLogoTall * side, spare - row, kLogoWide * w / shape});
        if (logo < least) logo = 0;
        const float slack = std::max(0.0f, h - card_tall - row - logo - (logo > 0 ? 3 : 2) * gap - (row > 0 ? gap : 0)) / 3;
        logo_middle_ = gap + slack + logo / 2;
        card_top_ = std::clamp(gap + slack + (logo > 0 ? logo + gap + slack : slack / 2), 0.0f, std::max(0.0f, h - card_tall));
        logo_wide_ = logo * shape;
    }
    below_.scale = row / kFigureTall;
    below_.feet = h - gap;
    below_.shift = 0;
    const float row_top = row > 0 ? h - gap - row : h, low = upright ? logo_middle_ - logo * logo_up_ : card_top_;
    sky_top_ = 0;
    sky_tall_ = row_top;
    float middle = upright ? 0 : logo_wide_ * logo_half_ * 1.01f;
    if (upright)
        for (const Place& p : taken[0])
            if (p.x < w / 2 && p.right() > w / 2 && p.y < low) middle = std::max({middle, w / 2 - p.x, p.right() - w / 2});
    lay_hearts(low, middle, upright, taken);
    for (int s = 0; s < 2; s++) spot_[s] = spot({(w - card_wide) / 2, card_top_, card_wide, card_tall}, row_top, taken[s]);
}

void Scene::place_menu(float w, float h, Place card, Place below, float gap) {
    if (!menu_) leave();
    laid_.clear();
    menu_ = true;
    w_ = w;
    h_ = h;
    k_ = std::min(h, 1.5f * w) / 1080;
    card_ = card;
    room_ = below;
    room_gap_ = gap;
}

void Scene::place_alone(float w, float h, bool calm) {
    if (calm && !calm_) leave();
    menu_ = dark_ = files_ = false;
    alone_ = true;
    calm_ = calm;
    w_ = w;
    h_ = h;
    k_ = std::min(h, 1.5f * w) / 1080;
    if (calm) {
        below_.scale = above_.scale = 0;
        sky_top_ = 0;
        sky_tall_ = h;
        const float ring = 2 * (kRingPixl + 2 * kRingEdge) * k_;  // what it takes of the width and the height
        logo_wide_ = std::max(0.0f, kRingLogo * std::min(w - ring, (h - ring) * (float)backdrop_->logo.w / (float)backdrop_->logo.h));
        logo_middle_ = h / 2;
        return;
    }
    below_.scale = above_.scale = k_;
    below_.feet = h - kAloneGap * k_;
    above_.feet = (kAloneTop + kFigureTall) * k_;
    above_.to_left = true;
    below_.shift = kAloneShift;
    sky_top_ = above_.feet;
    sky_tall_ = std::max(0.0f, below_.feet - kFigureTall * k_ - sky_top_);
    logo_wide_ = std::min(kAloneWide * w, kAloneFill * sky_tall_ * (float)backdrop_->logo.w / (float)backdrop_->logo.h);
    logo_middle_ = sky_top_ + sky_tall_ / 2;
}

void Scene::place_dark(float w, float h) {
    place_alone(w, h, true);
    dark_ = true;
}

void Scene::place_files(float w, float h) {
    place_alone(w, h, true);
    files_ = true;
}

// where there is room at the left edge; the right one is given mirrored
Scene::Spot Scene::spot(Place card, float row_top, const std::vector<Place>& taken) const {
    const float gap = kPeekGap * k_;
    const auto spare = [&](float wide, float from, float to) {
        std::vector<float> tops = {from};
        for (const Place& b : taken)
            if (b.x < wide + gap) tops.push_back(std::max(from, b.bottom() + gap));
        Spot best;
        for (float top : tops) {
            float low = to;
            for (const Place& b : taken)
                if (b.x < wide + gap && b.bottom() + gap > top) low = std::min(low, b.y - gap);
            if (low - top > (best.tall > 0 ? best.tall : kLow * k_)) best = {(top + low) / 2, wide, low - top};
        }
        return best;
    };
    const auto size = [&](const Spot& s) { return std::min({kFigure * k_, s.tall, s.wide / kPeekRoom}); };
    const Spot beside = spare(card.x - gap, card.y, row_top - gap), below = spare(w_ / 3, card.bottom() + gap, row_top - gap);
    return size(below) > size(beside) ? below : beside;
}

// The hearts' ways, from the page's side up beside the logo and out at the top; around the buttons in the corners.
void Scene::lay_hearts(float low, float middle, bool upright, const std::vector<Place> (&taken)[2]) {
    const float reach = w_ / 2 - middle - kLogoGap * k_, size = std::min(kHeart * k_, kHeartShare * reach), gap = kClear * k_;
    const auto way = [&](const std::vector<Place>& buttons) {
        const float r = heart_ / 2, m = r + kEdge * k_, x = reach - m, y = low - r - gap;
        if (heart_ <= 0 || x < heart_ || y < heart_) return Way{};
        for (int bend = 9; bend <= (upright ? 40 : 20); bend++) {
            const float cx = std::min(1.0f, (float)bend / 20) * x, cy = (float)bend / 40 * y, step = kStep * k_;
            Way w;
            bool clear = true;
            float past = 0, px = -m, py = y;
            w.points.emplace_back(px, py);
            constexpr int kParts = 400;
            for (int i = 1; i <= kParts && clear; i++) {
                const float t = (float)i / kParts, u = 1 - t, qx = -m * u * u + 2 * cx * u * t + x * t * t, qy = y * u * u + 2 * cy * u * t - m * t * t;
                past += std::hypot(qx - px, qy - py);
                px = qx, py = qy;
                for (; past >= step; past -= step) w.points.emplace_back(qx, qy);
                if (qx < -r || qy < -r) continue;
                for (const Place& b : buttons)
                    clear = clear && std::hypot(std::max({0.0f, b.x - qx, qx - b.right()}), std::max({0.0f, b.y - qy, qy - b.bottom()})) > r + gap;
            }
            if (clear) return w;
        }
        return Way{};
    };
    std::vector<Place> both = taken[0];
    both.insert(both.end(), taken[1].begin(), taken[1].end());
    // the same way at both sides, if need be with smaller hearts
    for (int part = 10; part >= 6; part--) {
        heart_ = size * (float)part / 10;
        way_[0] = way_[1] = way(both);
        if (!way_[0].points.empty()) break;
    }
    if (way_[0].points.empty()) {
        heart_ = size;
        for (int s = 0; s < 2 && !upright; s++) way_[s] = way(taken[s]);
    }
    apart_ = kHeartsApart * (upright ? size : heart_);
}

void Scene::add(const Picture& picture, bool adds) {
    const int from = (int)corners_->size();
    out_->push_back({&picture});
    out_->back().from = from;
    out_->back().adds = adds;
}

void Scene::quad(Place part, float x, float y, float w, float h, float degrees, uint32_t colour) {
    const float cs = std::cos(degrees * kPi / 180), sn = std::sin(degrees * kPi / 180);
    for (const int i : {0, 1, 2, 1, 3, 2}) {
        const float u = (float)(i & 1), v = (float)(i >> 1), dx = (u - 0.5f) * w, dy = (v - 0.5f) * h;
        corners_->push_back({x + dx * cs - dy * sn, y + dx * sn + dy * cs, part.x + u * part.w, part.y + v * part.h, colour});
    }
    out_->back().count += 6;
}

// It takes the place of a picture of its box around x, y, `wide` wide; the game's figures look to the left.
void Scene::figure(const Walker& who, float time, const Clip& clip, float x, float y, float wide, float degrees, bool mirrored, float alpha) {
    if (!who.figure->pose(clip.motion, clip.at(time))) return;
    add(who.sheet);
    Sprite& to = out_->back();
    who.figure->pieces(*corners_);
    to.count = (int)corners_->size() - to.from;
    const float s = wide / (who.box.right - who.box.left), middle = (who.box.left + who.box.right) / 2, height = (who.box.bottom + who.box.top) / 2;
    const float cs = std::cos(degrees * kPi / 180), sn = std::sin(degrees * kPi / 180);
    for (size_t i = (size_t)to.from; i < corners_->size(); i++) {
        Corner& c = (*corners_)[i];
        const float dx = (c.x - middle) * (mirrored ? -s : s), dy = (height - c.y) * s;
        c.x = x + dx * cs - dy * sn;
        c.y = y + dx * sn + dy * cs;
        c.colour = (c.colour & 0xFFFFFF) | (uint32_t)std::lround((float)(c.colour >> 24) * alpha) << 24;
    }
}

// All that are there at once: first what lies below, then their colours, which are added.
void Scene::draw_hearts(const std::vector<Heart>& all) {
    if (all.empty()) return;
    const uint32_t alpha = (uint32_t)std::lround(255 * std::min(1.0f, (now_ - hearts_since_) / kLate));
    for (const bool tint : {false, true}) {
        add(turning_->sheet, tint);
        for (const Heart& h : all) {
            const Place part = Hearts::at(h.frame, tint);
            quad(part, h.x, h.y, h.wide, h.wide * part.h / part.w, h.degrees, alpha << 24 | ((tint ? kHeartColours[h.colour] : 0xFFFFFF) & 0xFFFFFF));
        }
    }
}

// The Pixls and the hearts, scattered over the room beside, above and below the logo; each floats about its place.
void Scene::around() {
    const auto known = studio_->pixls();
    while (pixls_.size() < known.size()) pixls_.emplace_back(known[pixls_.size()], now_);
    const float logo_tall = logo_wide_ * (float)backdrop_->logo.h / (float)backdrop_->logo.w, beside = (w_ - logo_wide_) / 2, above = (sky_tall_ - logo_tall) / 2;
    constexpr int kColumns = 2, kRows = 4, kBeside = 2 * kColumns * kRows, kAll = kBeside + 4;
    size_t pixl = 0;
    int heart = 0;
    std::vector<Heart> hearts;
    for (int i = 0; i < kAll; i++) {
        const auto some = [&](float by) { return 2 * std::fmod((float)(i + 1) * by, 1.0f) - 1; };
        // the room for this one
        float wide = beside / kColumns, tall = sky_tall_ / kRows, x, y;
        const bool right = i % 2;
        bool is_pixl = true;
        if (i < kBeside) {
            const int column = i / 2 % kColumns, line = i / 2 / kColumns;
            is_pixl = (column + line) % 2 == 0;
            x = ((float)column + 0.5f) * wide;
            y = ((float)line + 0.5f) * tall;
        } else {
            wide = logo_wide_ / 2;
            tall = above;
            x = beside + wide / 2;
            y = i < kBeside + 2 ? tall / 2 : sky_tall_ - tall / 2;
        }
        if (right) x = w_ - x;
        const float size = std::min({(is_pixl ? kPixl : kAloneHeart) * k_, 0.9f * wide, 0.9f * tall}), turn = kPi * some(0.7548777f), slow = 1 + 0.3f * some(0.4142136f);
        x += some(0.618034f) * (wide - size) / 3 + 9 * k_ * std::sin(now_ * 0.9f * slow + turn);
        y += sky_top_ + some(0.5698403f) * (tall - size) / 3 + 8 * k_ * std::sin(now_ * 1.3f * slow + 2 * turn);
        if (is_pixl) {
            const size_t n = pixl++;
            if (n >= pixls_.size()) continue;
            const Walker& who = *pixls_[n].first;
            // they look at the logo
            figure(who, now_ * kFps + (float)i * 7, who.walk, x, y, size * std::min(1.0f, who.wide / who.tall), 5 * std::sin(now_ * 0.7f * slow + turn), !right, std::min(1.0f, (now_ - pixls_[n].second) / kLate));
        } else if (turning_) hearts.push_back({x, y, size, 0, now_ * kFps + (float)i * 11, heart++ % kPureHearts});
    }
    draw_hearts(hearts);
}

// All the Pixls evenly around the logo along the screen's edge, and the Pure Hearts between them.
void Scene::ring() {
    const auto known = studio_->pixls();
    while (pixls_.size() < known.size()) pixls_.emplace_back(known[pixls_.size()], now_);
    constexpr int kAll = kPixlCount + kPureHearts;
    const float inset = (kRingPixl / 2 + kRingEdge) * k_, wide = w_ - 2 * inset, tall = h_ - 2 * inset;
    if (wide <= 0 || tall <= 0) return;
    // clockwise from the middle of the top: straight sides and round corners
    const float r = kRingCorner * std::min(wide, tall), across = wide - 2 * r, down = tall - 2 * r, bow = kPi / 2 * r, whole = 2 * (across + down) + 4 * bow;
    const auto place = [&](float at) {
        float x = 0, y = -tall / 2, turn = 0;  // turn: where it goes, 0 to the right
        const auto on = [&](float by) { x += by * std::cos(turn), y += by * std::sin(turn); };
        for (const float side : {across / 2, down, across, down, across / 2}) {
            on(std::min(at, side));
            if ((at -= side) <= 0) break;
            const float angle = std::min(at, bow) / r, from = turn;
            x += r * (std::sin(from + angle) - std::sin(from));
            y += r * (std::cos(from) - std::cos(from + angle));
            turn += angle;
            if ((at -= bow) <= 0) break;
        }
        return std::pair{w_ / 2 + x, h_ / 2 + y};
    };
    const float most = 0.95f * whole / (float)kAll;
    std::vector<Heart> hearts;
    for (int i = 0; i < kAll; i++) {
        const int before = i * kPureHearts / kAll;
        const bool is_pixl = (i + 1) * kPureHearts / kAll == before;
        const float turn = 2 * kPi * std::fmod((float)(i + 1) * 0.618034f, 1.0f), size = std::min((is_pixl ? kRingPixl : kRingHeart) * k_, most);
        auto [x, y] = place((float)i * whole / (float)kAll);
        x += 5 * k_ * std::sin(now_ * 0.5f + turn);
        y += 6 * k_ * std::sin(now_ * 0.7f + 2 * turn);
        if (!is_pixl) {
            if (turning_) hearts.push_back({x, y, size, 0, now_ * kFps / 2 + (float)i * 11, before});
            continue;
        }
        const auto n = (size_t)(i - before);
        if (n >= pixls_.size()) continue;
        const Walker& who = *pixls_[n].first;
        figure(who, now_ * kFps / 2 + (float)i * 7, who.walk, x, y, size * std::min(1.0f, who.wide / who.tall), 3 * std::sin(now_ * 0.4f + turn), x < w_ / 2, std::min(1.0f, (now_ - pixls_[n].second) / kLate));
    }
    draw_hearts(hearts);
}

void Scene::hearts() {
    if (!turning_ && (turning_ = studio_->hearts())) hearts_since_ = now_ > 0 ? now_ : -kLate;
    if (alone_) return calm_ ? ring() : around();
    if (apart_ <= 0 || !turning_) return;
    const float moved = now_ * kHeartSpeed * k_, step = kStep * k_;
    std::vector<Heart> all;
    for (int s = 0; s < 2; s++) {
        const auto& points = way_[s].points;
        const float long_ = (float)((int)points.size() - 1) * step;
        for (int i = (int)std::ceil((moved - long_) / apart_); (float)i * apart_ < moved; i++) {
            const float at = (moved - (float)i * apart_) / step;
            const auto from = (size_t)std::max(0.0f, at);
            if (from + 1 >= points.size()) continue;
            const float part = at - (float)from, x = std::lerp(points[from].first, points[from + 1].first, part), y = std::lerp(points[from].second, points[from + 1].second, part);
            const int own = ((i % kPureHearts) + kPureHearts) % kPureHearts;
            all.push_back({s ? w_ - x : x, y, heart_, (s ? -kRock : kRock) * std::sin(now_ * 2 * kPi / 4 + (float)own * 0.7f), now_ * kFps + (float)((i % 90 + 90) % 90 * 11), own});
        }
    }
    draw_hearts(all);
}

float Scene::peek_scale(const Spot& s, const Walker& f) const {
    if (s.tall <= 0) return 0;
    const float cs = std::cos(kTilt * kPi / 180), sn = std::sin(kTilt * kPi / 180);
    const float k = std::min({kPeekScale * k_, s.tall / (f.tall * cs + f.wide * sn), s.wide / (2 * kPeekLeastOut * half_wide(f))});
    return k < kPeekLeast * k_ ? 0 : k;
}

void Scene::leave() {
    for (Row* r : {&below_, &above_}) {
        for (const Walking& f : r->figures) gone_.push_back(f.who->sheet.id);
        r->figures.clear();
    }
    if (guest_) gone_.push_back(guest_->sheet.id);
    guest_ = nullptr;
    for (const Standing& f : group_) gone_.push_back(f.who->sheet.id);
    group_.clear();
    for (auto& f : side_)
        if (f.who) gone_.push_back(std::exchange(f.who, nullptr)->sheet.id);
}

// All of them in one size, evenly over the room and never beyond it. Others take their place at once when all of these are there.
void Scene::stand() {
    while (coming_.size() < kStanding) {
        auto who = studio_->next_walker();
        if (!who) break;
        coming_.push_back({who, {}});
        who->figure->pose(who->pose.motion, who->pose.at(0));
        coming_.back().box = who->figure->seen();
    }
    if (coming_.size() == kStanding && (group_.empty() || others_)) {
        for (const Standing& f : group_) gone_.push_back(f.who->sheet.id);
        group_ = std::exchange(coming_, {});
        others_ = false;
    }
    float tallest = 0, wide = 0;
    const auto one = [](const Standing& f) { return f.who->wide / (f.who->box.right - f.who->box.left); };
    for (const Standing& f : group_) tallest = std::max(tallest, (f.box.top - f.box.bottom) * one(f)), wide += (f.box.right - f.box.left) * one(f);
    const auto count = (float)group_.size();
    const float k = std::min(room_.h / tallest, (room_.w - (count + 1) * room_gap_) / wide), gap = (room_.w - wide * k) / (count + 1);
    if (group_.empty() || !(k > 0)) return;
    float x = room_.x + gap;
    for (const Standing& f : group_) {
        const float s = k * one(f), w = (f.box.right - f.box.left) * s;
        const Box& all = f.who->box;
        figure(*f.who, 0, f.who->pose, x + ((all.left + all.right) / 2 - f.box.left) * s, room_.bottom() - ((all.bottom + all.top) / 2 - f.box.bottom) * s, f.who->wide * k);
        x += w + gap;
    }
}

void Scene::look_in() {
    for (int s = 0; s < 2; s++) {
        auto& f = side_[s];
        if (!f.who || f.leaves) {
            auto who = studio_->next_guest();
            if (!who && !f.who) return;
            if (who) {
                if (f.who) gone_.push_back(f.who->sheet.id);
                f = {who, std::uniform_real_distribution<float>()(chance_), false};
            }
        }
        const float room = std::max(card_.x, w_ - card_.right()), k = std::min(room / (kMenuPeekOut * f.who->wide), kMenuPeek * k_ / f.who->tall);
        const float wide = f.who->wide * k, tall = f.who->tall * k, x = wide * (kMenuPeekOut - 0.5f);
        figure(*f.who, 0, f.who->pose, s ? w_ - x : x, std::lerp(card_.y + tall, card_.bottom() - tall, f.height), wide, s ? -kTilt : kTilt, s == 0);
    }
}

void Scene::peek() {
    const int n = (int)(now_ / kPeekEvery);
    const float into = now_ - (float)n * kPeekEvery - kPeekFirst;
    if (guest_ && visit_ != n) gone_.push_back(std::exchange(guest_, nullptr)->sheet.id);
    if (into < 0 || into >= kPeek) return;
    const int first = n % 2 ? 0 : 1;
    const auto side_of = [&](const Walker& f) { return peek_scale(spot_[first], f) > 0 ? first : peek_scale(spot_[1 - first], f) > 0 ? 1 - first : -1; };
    while (!guest_) {
        if (into > kPeekIn / 2 || !(guest_ = studio_->next_guest())) return;  // too late for this time
        visit_ = n;
        if (side_of(*guest_) < 0) gone_.push_back(std::exchange(guest_, nullptr)->sheet.id);
    }
    const int side = side_of(*guest_);
    if (side < 0) return;
    const float s = peek_scale(spot_[side], *guest_), half = half_wide(*guest_) * s, rest = std::min(2 * kPeekOut * half, spot_[side].wide);
    const float a = std::min(1.0f, std::min(into, kPeek - into) / kPeekIn), x = rest * a * a * (3 - 2 * a) - half;
    figure(*guest_, std::max(0.0f, into - kPeekIn) * kFps, guest_->pose, side ? w_ - x : x, spot_[side].middle, guest_->wide * s, side ? -kTilt : kTilt, side == 0);
}

// Count Bleck crosses the page, as Kamek does in Paint Splash: each time at another height, from the other side. On the pages
// he has all of it above the row, in front of everything (front()); on the second screen Kamek's part between the rows.
void Scene::flight() {
    const auto who = studio_->flyer();
    if (!who || sky_tall_ <= 0) return;
    const int n = (int)std::floor((now_ - kFirstPass) / kPass);
    if (n < 0) return;
    const float tall = kFlyer * kFigureTall * k_, wide = tall * who->wide / who->tall, into = now_ - kFirstPass - (float)n * kPass;
    const bool stops = n % 3 == 2, open = n % 3 == 1, to_left = n % 2;
    const float opens = open ? 0 : stops ? kOpensLate : kOpensAt, across = kAcross + (stops ? kStays + kBrakes : 0);
    const auto flown = [&](float t) {  // of his way, as seconds without the stop
        if (!stops || t < kStopsAt - kBrakes / 2) return t;
        const float into_it = t - (kStopsAt - kBrakes / 2), on = into_it - kBrakes - kStays;
        if (on > kBrakes) return t - kStays - kBrakes;
        const float braked = std::min(into_it, kBrakes), sped = std::max(on, 0.0f);
        return kStopsAt - kBrakes / 2 + braked - braked * braked / (2 * kBrakes) + sped * sped / (2 * kBrakes);
    };
    const auto place = [&](float t) {
        const auto some = [&](float by) { return std::fmod((float)(n % 1000) * by + 0.5f, 1.0f); };
        if (calm_) {
            // Nothing else changes the picture much, so he wipes all of it in some passes, against burn-in: side by side, those
            // next to each other not in a row.
            const int lanes = std::max(1, (int)std::ceil(h_ / (kSweep * tall))) | 1, lane = n * 2 % lanes;
            const float x = (to_left ? -1.0f : 1.0f) * (w_ + wide) * (flown(t) / kAcross - 0.5f);
            return std::pair{w_ / 2 + x, h_ * ((float)lane + 0.5f) / (float)lanes + kFlyBob * k_ * std::sin(t * 2 * kPi / 1.2f)};
        }
        const float slope = kSlope * (2 * some(0.7548777f) - 1), edge = tall / 2 + std::abs(slope) * w_ / 2 + kFlyBob * k_;
        const float from = alone_ ? kFlyLow * sky_tall_ : std::min(edge, sky_tall_ / 2), to = alone_ ? kFlyHigh * sky_tall_ : sky_tall_ - from;
        const float height = sky_top_ + from + (to - from) * some(0.618034f);
        const float x = (to_left ? -1.0f : 1.0f) * (w_ + wide) * (flown(t) / kAcross - 0.5f);
        return std::pair{w_ / 2 + x, height + slope * x + kFlyBob * k_ * std::sin(t * 2 * kPi / 1.2f)};
    };
    const Picture& hearts = backdrop_->hearts;
    if (!alone_ && hearts.w) {
        add(hearts);
        const float opened = opens + (open ? 0 : kOpening), shed = into - opened;
        for (int i = std::max(0, (int)std::ceil((shed - kFloat) / kShed)); (float)i * kShed < std::min(shed, across - opened); i++) {
            const auto any = [&](float by) { return std::fmod((float)(n % 100 * 41 + i) * by, 1.0f); };
            const float age = shed - (float)i * kShed, flung = 1 - std::exp(-2.5f * age), turn = 2 * kPi * any(0.7548777f);
            const auto [from_x, from_y] = place(opened + (float)i * kShed);
            const float x = from_x + k_ * (kThrown * std::cos(turn) * flung + kSway * flung * std::sin(age * (1.6f + any(0.4142136f)) + turn));
            const float y = from_y + tall * 0.2f + k_ * (kThrown * std::sin(turn) * flung + kSink * age);
            const float grown = std::min(1.0f, age / 0.25f), size = k_ * (kLittle + kLittleMore * any(0.5698403f)) * grown * (2 - grown);
            const auto alpha = (uint32_t)std::lround(255 * std::clamp((kFloat - age) / 1.5f, 0.0f, 1.0f));
            const float side = (float)hearts.h;
            quad({(float)(i % kPureHearts) * side, 0, side, side}, x, y, size, size, 16 * std::sin(age * 2.1f + turn), alpha << 24 | 0xFFFFFF);
        }
    }
    if (into >= across) return;
    const auto [x, y] = place(into);
    const auto shown = [&](const Clip& clip, float since) { figure(*who, (into - since) * kFps, clip, x, y, wide, 0, !to_left); };
    const auto lasts = [&](Flying which) { return who->poses[which].frames / kFps; };
    if (into >= opens + (open ? 0 : lasts(kOpens))) shown(who->walk, 0);
    else if (into >= opens) shown(who->poses[kOpens], opens);
    else if (stops && into >= kLowersAt && into < kLowersAt + lasts(kLowers)) shown(who->poses[kLowers], kLowersAt);
    else if (stops && into >= kPointsAt + lasts(kPoints) && into < kLowersAt) shown(who->poses[kPointing], kPointsAt + lasts(kPoints));
    else if (stops && into >= kPointsAt && into < kLowersAt) shown(who->poses[kPoints], kPointsAt);
    else shown(who->poses[kClosed], 0);
}

void Scene::row(Row& r) {
    if (r.scale <= 0) return;
    const float walk = walked(now_, r.shift), come = kSpeed * walk;
    const int n = last_stop(now_, r.shift);
    const bool stopped = n >= 0 && now_ - stop_at(n, r.shift) < kStop;
    while (!r.figures.empty() && (come - r.figures.front().start - r.figures.front().who->wide / 2) * r.scale > w_) {
        gone_.push_back(r.figures.front().who->sheet.id);
        r.figures.pop_front();
    }
    // At first the page is full, from the leader on; then each one comes in from the edge, behind the last one.
    for (;;) {
        const float behind = r.figures.empty() ? come - w_ / r.scale : r.figures.back().start + r.figures.back().who->wide / 2 + kSpacing;
        if (behind > come + kSpacing) {
            r.filled = true;
            break;
        }
        auto who = studio_->next_walker();
        if (!who) break;
        if (alone_ && who->pixl) {  // they are around the logo
            gone_.push_back(who->sheet.id);
            continue;
        }
        r.figures.push_back({who, (r.filled ? std::max(behind, come) : behind) + who->wide / 2});
    }
    for (const Walking& f : r.figures) {
        const float wide = f.who->wide * r.scale, tall = f.who->tall * r.scale, x = (come - f.start) * r.scale;
        if (x + wide / 2 <= 0) continue;
        const std::vector<Clip>& poses = f.who->poses;
        const Clip& pose = !stopped || poses.empty() ? f.who->pose : poses[(size_t)n % poses.size()];
        figure(*f.who, stopped ? (now_ - stop_at(n, r.shift)) * kFps : (walk + f.start) * kFps, stopped ? pose : f.who->walk, r.to_left ? w_ - x : x, r.feet + f.who->low * r.scale - tall / 2, wide, 0, !r.to_left);
    }
}

void Scene::change_menu() {
    others_ = true;
    for (auto& f : side_) f.leaves = true;
}

void Scene::dash(float seconds, float x, float y, float wide, std::vector<Sprite>& out, std::vector<Corner>& corners) {
    out.clear();
    corners.clear();
    out_ = &out, corners_ = &corners;
    figure(*backdrop_->dash, seconds * kFps, backdrop_->dash->walk, x, y, wide, 0, true);
}

// They drift to the left, the large ones faster, each at a height of its own.
void Scene::squares(const Picture& p, int count, float least, float most, float alpha) {
    if (p.pixels.empty()) return;
    const auto part = [](float v) { return v - std::floor(v); };
    for (int i = 0; i < count; i++) {
        const float large = part((float)i * 0.618034f), size = (least + (most - least) * large * large) * h_, way = w_ + size;
        const float x = way * part((float)i * 0.754878f - now_ * (0.006f + 0.012f * large)) - size / 2, y = h_ * part((float)i * 0.569840f + 0.1f);
        out_->push_back({&p, x, y, size, size, 0, alpha});
    }
}

// He drifts about, so that nothing of him stands still on the display, and now and then spreads his cape.
void Scene::hovers() {
    constexpr float kTall = 0.62f, kMostWide = 0.7f, kRound = 18, kSpreads = 9, kCloses = 14;
    if (const Picture& gloom = backdrop_->gloom; gloom.h) {  // as dim as behind the book
        const float wide = h_ * (float)gloom.w / (float)gloom.h;
        for (float x = -std::fmod(now_ * 0.01f * h_, wide); x < w_; x += wide) out_->push_back({&gloom, x + wide / 2, h_ / 2, wide, h_, 0, 0.6f});
    }
    squares(backdrop_->hole, 14, 0.03f, 0.17f, 0.9f);
    const auto who = studio_->flyer();
    if (!who) return;
    const float wide = std::min(kTall * h_ * who->wide / who->tall, kMostWide * w_), at = std::fmod(now_, kRound);
    const float x = w_ * (0.5f + 0.07f * std::sin(now_ * 2 * kPi / 47)), y = h_ * (0.5f + 0.05f * std::sin(now_ * 2 * kPi / 31) + 0.012f * std::sin(now_ * 2 * kPi / 5));
    const Clip& opens = who->poses[kOpens];
    const float takes = opens.frames / kFps;
    if (at < kSpreads) figure(*who, now_ * kFps, who->poses[kClosed], x, y, wide);
    else if (at < kSpreads + takes) figure(*who, (at - kSpreads) * kFps, opens, x, y, wide);
    else if (at < kCloses) figure(*who, now_ * kFps, who->walk, x, y, wide);
    else if (at < kCloses + takes) figure(*who, std::max(0.0f, opens.frames - (at - kCloses) * kFps - 1), opens, x, y, wide);
    else figure(*who, now_ * kFps, who->poses[kClosed], x, y, wide);
}

void Scene::draw(float seconds, std::vector<Sprite>& out, std::vector<Corner>& corners) {
    out.clear();
    corners.clear();
    out_ = &out, corners_ = &corners;
    if (seconds_ >= 0) now_ += std::clamp(seconds - seconds_, 0.0f, 0.25f);
    seconds_ = seconds;
    if (!ready() || w_ <= 0 || h_ <= 0) return;
    if (menu_) {
        look_in();
        return stand();
    }
    if (dark_) return hovers();
    const Backdrop& b = *backdrop_;
    if (!files_) out.push_back({&b.sky, w_ / 2, h_ / 2, w_, h_});
    const auto strip = [&](const Picture& p, float middle, float wide, float tall, float from, float alpha) {
        for (float x = -std::fmod(from, wide); x < w_; x += wide) out.push_back({&p, x + wide / 2, middle, wide, tall, 0, alpha});
    };
    if (files_) squares(b.frame, 16, 0.12f, 0.6f, 1);
    else {
        strip(b.clouds, 0.42f * h_, kCloudsWide * 0.6f * h_, kCloudsTall * 0.6f * h_, (now_ * 0.008f + 0.5f) * h_, 0.5f);
        strip(b.clouds, 0.2f * h_, kCloudsWide * h_, kCloudsTall * h_, now_ * 0.016f * h_, 0.9f);
        strip(b.hills, h_ * (1 - kHillsTall / 2), kHillsWide * h_, kHillsTall * h_, 0, 1);
    }
    hearts();
    if (!alone_) peek();
    if (logo_wide_ > 0) {
        const float wide = logo_wide_ * (1 + 0.01f * std::sin(now_ * 2 * kPi / 11));
        out.push_back({&b.logo, w_ / 2, logo_middle_ + kBob * k_ * std::sin(now_ * 2 * kPi / 7), wide, wide * (float)b.logo.h / (float)b.logo.w});
    }
    row(above_);
    row(below_);
    if (alone_) flight();
}

void Scene::front(std::vector<Sprite>& out, std::vector<Corner>& corners) {
    out.clear();
    corners.clear();
    out_ = &out, corners_ = &corners;
    if (ready() && w_ > 0 && h_ > 0 && !alone_ && !menu_) flight();
}

}  // namespace art
