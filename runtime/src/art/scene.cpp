// SPDX-License-Identifier: MPL-2.0
// After Paint Splash's runtime/src/ui/setup_art.cpp.
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace art {
namespace {

constexpr float kPi = 3.14159265f, kFps = 60, kGap = 24, kLeast = 60, kLogoTall = 0.36f, kLogoWide = 0.6f, kRowShare = 0.4f, kSpacing = 42, kBob = 4;
constexpr float kSpeed = 80, kLead = 0.75f, kAppear = 0.4f, kStop = 1.6f, kStopEvery = 7.5f, kFirstStop = 3;
constexpr float kPeekIn = 0.6f, kPeekHold = 2.6f, kPeek = 2 * kPeekIn + kPeekHold, kPeekEvery = 8, kPeekFirst = 2, kPeekGap = 14, kPeekScale = 1.49f, kPeekOut = 0.8f, kPeekLeastOut = 0.5f,
                kTilt = 10, kPeekLeast = 0.6f, kFigure = 180, kLow = 90;
constexpr float kMenuPeek = 225, kMenuOut = 0.6f;  // in the menu: how tall at most, how much of it is to be seen
// of the height, as on the game's title: a row of hills is 290 of 480 high and 344 wide, one of clouds 160 and 860
constexpr float kHillsTall = 290 / 480.0f, kHillsWide = 344 / 480.0f, kCloudsTall = 160 / 480.0f, kCloudsWide = 860 / 480.0f;

constexpr float kPass = 14, kFirstPass = 6, kAcross = 4.2f, kFlyLow = 0.3f, kFlyHigh = 0.65f, kSlope = 0.12f, kFlyBob = 10, kFlyLean = 8;

// the little hearts that Count Bleck loses on his way: one after each kShed seconds, each there for kFloat
constexpr float kShed = 0.11f, kFloat = 5, kLittle = 30, kLittleMore = 22, kThrown = 55, kSink = 42, kSway = 16;

constexpr float kHeart = 120, kHeartShare = 0.34f, kHeartSpeed = 65, kHeartsApart = 1.5f, kEdge = 6, kClear = 16, kLogoGap = 25, kStep = 4;

// the second screen, after Paint Splash's MenuLineup
constexpr float kAloneTop = 28, kAloneGap = 40, kAloneWide = 0.72f, kAloneFill = 0.62f, kAloneAhead = 3.75f, kAlonePass = 6, kPixl = 105, kAloneHeart = 76;

float stop_at(int n) { return kFirstStop + (float)n * kStopEvery; }
int last_stop(float t) { return (int)std::floor((t - kFirstStop) / kStopEvery); }

// how long the row has walked by now
float walked(float t) {
    const int n = last_stop(t);
    return n < 0 ? t : t - (float)n * kStop - std::min(kStop, t - stop_at(n));
}

float half_wide(const Walker& f) { return (f.wide * std::cos(kTilt * kPi / 180) + f.tall * std::sin(kTilt * kPi / 180)) / 2; }

}  // namespace

bool Scene::ready() { return backdrop_ || (backdrop_ = studio_->backdrop()); }

void Scene::place(float w, float h, Place left, Place right, float card_wide, float card_tall) {
    w_ = w;
    h_ = h;
    const float side = std::min(w, h), shape = (float)backdrop_->logo.w / (float)backdrop_->logo.h;
    k_ = std::min(side, 1.5f * w) / 1080;
    const float gap = kGap * k_, least = kLeast * k_, spare = std::max(0.0f, h - card_tall - 4 * gap);
    float row = std::min(kFigureTall * k_, kRowShare * spare);
    if (row < least) row = 0;
    menu_ = false;
    alone_ = false;
    below_.scale = row / kFigureTall;
    below_.feet = h - gap;
    above_.scale = 0;
    float logo = std::min({kLogoTall * side, spare - row, kLogoWide * w / shape});
    if (logo < least) logo = 0;
    const float slack = std::max(0.0f, h - card_tall - row - logo - (logo > 0 ? 3 : 2) * gap - (row > 0 ? gap : 0)) / 3;
    logo_middle_ = gap + slack + logo / 2;
    card_top_ = std::clamp(gap + slack + (logo > 0 ? logo + gap + slack : slack / 2), 0.0f, std::max(0.0f, h - card_tall));
    logo_wide_ = logo * shape;
    sky_top_ = 0;
    sky_tall_ = card_top_;

    const float row_top = row > 0 ? h - gap - row : h;
    std::vector<Place> taken[2];
    for (const Place& p : {left, right})
        if (p.w > 0) taken[0].push_back(p), taken[1].push_back({w - p.right(), p.y, p.w, p.h});
    const bool upright = h > w;
    const float top = logo_middle_ - logo / 2;
    float middle = upright ? 0 : logo_wide_ / 2;
    if (upright)
        for (const Place& p : taken[0])
            if (p.x < w / 2 && p.right() > w / 2 && p.y < top) middle = std::max({middle, w / 2 - p.x, p.right() - w / 2});
    lay_hearts(upright && logo > 0 ? top : card_top_, middle, upright, taken);
    for (int s = 0; s < 2; s++) spot_[s] = spot({(w - card_wide) / 2, card_top_, card_wide, card_tall}, row_top, taken[s]);
}

void Scene::place_menu(float w, float h, Place card, Place below) {
    if (!menu_) leave();
    menu_ = true;
    w_ = w;
    h_ = h;
    k_ = std::min(h, 1.5f * w) / 1080;
    card_ = card;
    room_ = below;
}

void Scene::place_alone(float w, float h) {
    menu_ = false;
    alone_ = true;
    w_ = w;
    h_ = h;
    k_ = std::min(h, 1.5f * w) / 1080;
    below_.scale = above_.scale = k_;
    below_.feet = h - kAloneGap * k_;
    above_.feet = (kAloneTop + kFigureTall) * k_;
    above_.to_left = true;
    above_.ahead = kAloneAhead;
    sky_top_ = above_.feet;
    sky_tall_ = std::max(0.0f, below_.feet - kFigureTall * k_ - sky_top_);
    logo_wide_ = std::min(kAloneWide * w, kAloneFill * sky_tall_ * (float)backdrop_->logo.w / (float)backdrop_->logo.h);
    logo_middle_ = sky_top_ + sky_tall_ / 2;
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
    const auto size = [&](const Spot& s) { return std::min({kFigure * k_, s.tall, s.wide / kPeekOut}); };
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
    apart_ = kHeartsApart * heart_;
}

// The Pixls and the hearts, scattered over the room beside, above and below the logo; each floats about its place.
void Scene::around(std::vector<Sprite>& out) {
    const auto known = studio_->pixls();
    while (pixls_.size() < known.size()) pixls_.emplace_back(known[pixls_.size()], now_);
    const float logo_tall = logo_wide_ * (float)backdrop_->logo.h / (float)backdrop_->logo.w, beside = (w_ - logo_wide_) / 2, above = (sky_tall_ - logo_tall) / 2;
    constexpr int kColumns = 2, kRows = 4, kBeside = 2 * kColumns * kRows, kAll = kBeside + 4;
    size_t pixl = 0, heart = 0;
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
        const Picture* p = nullptr;
        float since = hearts_since_;
        if (is_pixl) {
            const size_t n = pixl++;
            if (n >= pixls_.size()) continue;
            p = &pixls_[n].first->at(now_ * kFps + (float)i * 7);
            since = pixls_[n].second;
        } else {
            const size_t n = heart++;
            if (!turning_) continue;
            p = &(*turning_)[n % turning_->size()].at(now_ * kFps + (float)i * 11);
        }
        if (!p->w) continue;
        const float scale = size / (float)std::max(p->w, p->h);
        // they look at the logo
        out.push_back({p, x, y, (float)p->w * scale, (float)p->h * scale, is_pixl ? 5 * std::sin(now_ * 0.7f * slow + turn) : 0, std::min(1.0f, (now_ - since) / kAppear), is_pixl && !right});
    }
}

void Scene::hearts(std::vector<Sprite>& out) {
    if (!turning_ && (turning_ = studio_->hearts())) hearts_since_ = now_;
    if (alone_) return around(out);
    if (apart_ <= 0 || !turning_) return;
    const float moved = now_ * kHeartSpeed * k_, step = kStep * k_;
    const auto count = (int)turning_->size();
    const float alpha = std::min(1.0f, (now_ - hearts_since_) / kAppear);
    for (int s = 0; s < 2; s++) {
        const auto& points = way_[s].points;
        const float all = (float)((int)points.size() - 1) * step;
        for (int i = (int)std::ceil((moved - all) / apart_); (float)i * apart_ < moved; i++) {
            const float at = (moved - (float)i * apart_) / step;
            const auto from = (size_t)std::max(0.0f, at);
            const Clip& c = (*turning_)[(size_t)(((i % count) + count) % count)];
            const Picture& p = c.at(now_ * kFps + (float)((i % 90 + 90) % 90 * 11));
            if (from + 1 >= points.size() || !p.w) continue;
            const float part = at - (float)from, x = std::lerp(points[from].first, points[from + 1].first, part), y = std::lerp(points[from].second, points[from + 1].second, part);
            out.push_back({&p, s ? w_ - x : x, y, heart_, heart_ * (float)p.h / (float)p.w, 0, alpha});
        }
    }
}

float Scene::peek_scale(const Spot& s, const Walker& f) const {
    if (s.tall <= 0) return 0;
    const float cs = std::cos(kTilt * kPi / 180), sn = std::sin(kTilt * kPi / 180);
    const float k = std::min({kPeekScale * k_, s.tall / (f.tall * cs + f.wide * sn), s.wide / (2 * kPeekLeastOut * half_wide(f))});
    return k < kPeekLeast * k_ ? 0 : k;
}

void Scene::let_go(const std::shared_ptr<const Walker>& who) {
    for (const Clip* c : {&who->walk, &who->pose})
        for (const Picture& p : c->pictures) gone_.push_back(p.id);
}

void Scene::leave() {
    for (Row* r : {&below_, &above_}) {
        for (const Walking& f : r->figures) let_go(f.who);
        r->figures.clear();
    }
    if (guest_) let_go(guest_);
    guest_ = nullptr;
    for (const Standing& f : group_) let_go(f.who);
    group_.clear();
    for (auto& f : side_)
        if (f.who) let_go(std::exchange(f.who, nullptr));
}

// where a picture is not empty
static Place seen(const Picture& p) {
    int x0 = p.w, x1 = 0, y0 = p.h, y1 = 0;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++)
            if (p.pixels[(size_t)y * p.w + x] >> 24 > 32) x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
    return {(float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0)};
}

// All of them in one size, evenly over the room and never beyond it.
void Scene::stand(std::vector<Sprite>& out) {
    while (group_.size() < kStanding) {
        auto who = studio_->next_walker();
        if (!who) return;
        const Place s = who->pixl ? Place{} : seen(who->pose.at(0));
        if (s.w <= 0) {
            let_go(who);
            continue;
        }
        group_.push_back({who, s});
        group_since_ = now_;
    }
    const float least = kGap * k_;
    float tallest = 0, wide = 0;
    for (const Standing& f : group_) {
        const float one = f.who->wide / (float)f.who->pose.at(0).w;
        tallest = std::max(tallest, f.seen.h * one), wide += f.seen.w * one;
    }
    const float k = std::min(room_.h / tallest, (room_.w - (kStanding + 1) * least) / wide), gap = (room_.w - wide * k) / (kStanding + 1);
    if (!(k > 0)) return;
    float x = room_.x + gap;
    for (const Standing& f : group_) {
        const Picture& p = f.who->pose.at(0);
        const float one = k * f.who->wide / (float)p.w;
        out.push_back({&p, x + ((float)p.w / 2 - f.seen.x) * one, room_.bottom() + ((float)p.h / 2 - f.seen.bottom()) * one, (float)p.w * one, (float)p.h * one, 0,
                       std::min(1.0f, (now_ - group_since_) / kAppear)});
        x += f.seen.w * one + gap;
    }
}

void Scene::look_in(std::vector<Sprite>& out) {
    for (int s = 0; s < 2; s++) {
        auto& f = side_[s];
        if (!f.who) {
            if (!(f.who = studio_->next_guest())) return;
            f.since = now_;
            f.height = std::uniform_real_distribution<float>()(chance_);
        }
        const float room = s ? w_ - card_.right() : card_.x, part = 2 * kMenuOut * half_wide(*f.who), k = std::min(room / part, kMenuPeek * k_ / f.who->tall);
        const float tall = f.who->tall * k, a = std::min(1.0f, (now_ - f.since) / kPeekIn), x = part * k * a * a * (3 - 2 * a) - half_wide(*f.who) * k;
        out.push_back({&f.who->pose.at((now_ - f.since) * kFps), s ? w_ - x : x, std::lerp(card_.y + tall, card_.bottom() - tall, f.height), f.who->wide * k, tall, s ? -kTilt : kTilt, 1, s == 0});
    }
}

void Scene::peek(std::vector<Sprite>& out) {
    const int n = (int)(now_ / kPeekEvery);
    const float into = now_ - (float)n * kPeekEvery - kPeekFirst;
    if (guest_ && visit_ != n) {
        let_go(guest_);
        guest_ = nullptr;
    }
    if (into < 0 || into >= kPeek) return;
    if (!guest_) {
        if (into > kPeekIn / 2 || !(guest_ = studio_->next_guest())) return;  // too late for this time
        visit_ = n;
    }
    int side = n % 2 ? 0 : 1;
    float s = peek_scale(spot_[side], *guest_);
    if (s <= 0) s = peek_scale(spot_[side = 1 - side], *guest_);
    if (s <= 0) return;
    const float half = half_wide(*guest_) * s, rest = std::min(2 * kPeekOut * half, spot_[side].wide);
    const float a = std::min(1.0f, std::min(into, kPeek - into) / kPeekIn), x = rest * a * a * (3 - 2 * a) - half;
    // the game's figures look to the left
    out.push_back({&guest_->pose.at(std::max(0.0f, into - kPeekIn) * kFps), side ? w_ - x : x, spot_[side].middle, guest_->wide * s, guest_->tall * s, side ? -kTilt : kTilt, 1, side == 0});
}

// Count Bleck crosses the page, as Kamek does in Paint Splash: each time at another height, from the other side.
void Scene::flight(std::vector<Sprite>& out) const {
    const float pass = alone_ ? kAlonePass : kPass;
    const int n = std::max(0, (int)std::floor((now_ - kFirstPass) / pass));
    const float into = now_ - kFirstPass - (float)n * pass;
    const auto who = studio_->flyer();
    if (into < 0 || into >= kAcross + kFloat || !who) return;
    const auto some = [&](float by) { return std::fmod((float)(n % 1000) * by + 0.5f, 1.0f); };
    const float wide = who->wide * k_, tall = who->tall * k_, way = n % 2 ? -1.0f : 1.0f;
    const float height = sky_top_ + sky_tall_ * (kFlyLow + (kFlyHigh - kFlyLow) * some(0.618034f)), slope = kSlope * (2 * some(0.381966f) - 1);
    const auto place = [&](float t) {
        const float x = way * (w_ + wide) * (t / kAcross - 0.5f);
        return std::pair{w_ / 2 + x, height + slope * x + kFlyBob * k_ * std::sin(t * 2 * kPi / 1.2f)};
    };
    for (int i = std::max(0, (int)std::ceil((into - kFloat) / kShed)); !alone_ && (float)i * kShed < std::min(into, kAcross); i++) {
        const Picture& p = backdrop_->hearts[(size_t)i % backdrop_->hearts.size()];
        if (!p.w) continue;
        const auto any = [&](float by) { return std::fmod((float)(n % 100 * 41 + i) * by, 1.0f); };
        const float age = into - (float)i * kShed, flung = 1 - std::exp(-2.5f * age), turn = 2 * kPi * any(0.7548777f);
        const auto [from_x, from_y] = place((float)i * kShed);
        const float x = from_x + k_ * (kThrown * std::cos(turn) * flung + kSway * flung * std::sin(age * (1.6f + any(0.4142136f)) + turn));
        const float y = from_y + k_ * (tall / k_ * 0.2f + kThrown * std::sin(turn) * flung + kSink * age);
        const float grown = std::min(1.0f, age / 0.25f), size = k_ * (kLittle + kLittleMore * any(0.5698403f)) * grown * (2 - grown);
        out.push_back({&p, x, y, size, size, 16 * std::sin(age * 2.1f + turn), std::min(1.0f, (kFloat - age) / 1.5f)});
    }
    if (into >= kAcross) return;
    const auto [x, y] = place(into);
    out.push_back({&who->walk.at(into * kFps), x, y, wide, tall, way * kFlyLean});
}

void Scene::row(Row& r, std::vector<Sprite>& out) {
    if (r.scale <= 0) return;
    const float clock = now_ + r.ahead, walk = walked(clock), come = kSpeed * walk;
    const int n = last_stop(clock);
    const bool stopped = n >= 0 && clock - stop_at(n) < kStop;
    while (!r.figures.empty() && (come - r.figures.front().start - r.figures.front().who->wide / 2) * r.scale > w_) {
        let_go(r.figures.front().who);
        r.figures.pop_front();
    }
    // At first the page fills up from the leader on; then each one comes in from the edge, behind the last one.
    for (;;) {
        const float behind = r.figures.empty() ? come - (alone_ ? 1 : kLead) * w_ / r.scale : r.figures.back().start + r.figures.back().who->wide / 2 + kSpacing;
        if (behind > come + kSpacing) {
            r.filled = true;
            break;
        }
        auto who = studio_->next_walker();
        if (!who) break;
        if (alone_ && who->pixl) {  // they are around the logo
            let_go(who);
            continue;
        }
        const float half = who->wide / 2;
        r.figures.push_back({who, r.filled ? std::max(behind, come) + half : behind + half, now_});
        if (alone_) break;  // the other row has its turn
    }
    for (const Walking& f : r.figures) {
        const float wide = f.who->wide * r.scale, tall = f.who->tall * r.scale, x = (come - f.start) * r.scale;
        if (x + wide / 2 <= 0) continue;
        const Picture& p = stopped ? f.who->pose.at((clock - stop_at(n)) * kFps) : f.who->walk.at((walk + f.start) * kFps);
        out.push_back({&p, r.to_left ? w_ - x : x, r.feet + f.who->low * r.scale - tall / 2, wide, tall, 0, std::min(1.0f, (now_ - f.since) / kAppear), !r.to_left});
    }
}

void Scene::draw(float seconds, std::vector<Sprite>& out) {
    out.clear();
    if (seconds_ >= 0) now_ += std::clamp(seconds - seconds_, 0.0f, 0.25f);
    seconds_ = seconds;
    if (!ready() || w_ <= 0 || h_ <= 0) return;
    const Backdrop& b = *backdrop_;
    out.push_back({&b.sky, w_ / 2, h_ / 2, w_, h_});
    const auto strip = [&](const Picture& p, float middle, float wide, float tall, float from, float alpha) {
        for (float x = -std::fmod(from, wide); x < w_; x += wide) out.push_back({&p, x + wide / 2, middle, wide, tall, 0, alpha});
    };
    const float blown = menu_ ? 0 : now_;
    strip(b.clouds, 0.42f * h_, kCloudsWide * 0.6f * h_, kCloudsTall * 0.6f * h_, (blown * 0.008f + 0.5f) * h_, 0.5f);
    strip(b.clouds, 0.2f * h_, kCloudsWide * h_, kCloudsTall * h_, blown * 0.016f * h_, 0.9f);
    strip(b.hills, h_ * (1 - kHillsTall / 2), kHillsWide * h_, kHillsTall * h_, 0, 1);
    if (menu_) {
        look_in(out);
        return stand(out);
    }
    hearts(out);
    if (!alone_) peek(out);
    if (logo_wide_ > 0) {
        const float wide = logo_wide_ * (1 + 0.01f * std::sin(now_ * 2 * kPi / 11));
        out.push_back({&b.logo, w_ / 2, logo_middle_ + kBob * k_ * std::sin(now_ * 2 * kPi / 7), wide, wide * (float)b.logo.h / (float)b.logo.w});
    }
    flight(out);
    // the shorter row takes the next figure
    Row* const rows[] = {&below_, &above_};
    const bool swap = above_.figures.size() < below_.figures.size();
    row(*rows[swap], out);
    row(*rows[!swap], out);
}

}  // namespace art
