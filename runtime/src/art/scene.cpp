// SPDX-License-Identifier: MPL-2.0
// After Paint Splash's runtime/src/ui/setup_art.cpp.
#include "scene.h"

#include <algorithm>
#include <cmath>

namespace art {
namespace {

constexpr float kPi = 3.14159265f, kFps = 60, kGap = 24, kLeast = 60, kLogoTall = 0.36f, kLogoWide = 0.6f, kRowShare = 0.4f, kSpacing = 42, kBob = 4;
constexpr float kSpeed = 80, kLead = 0.75f, kAppear = 0.4f, kStop = 1.6f, kStopEvery = 7.5f, kFirstStop = 3;
constexpr float kPeekIn = 0.6f, kPeekHold = 2.6f, kPeek = 2 * kPeekIn + kPeekHold, kPeekEvery = 8, kPeekFirst = 2, kPeekGap = 14, kPeekScale = 1.49f, kPeekOut = 0.8f, kPeekLeastOut = 0.5f,
                kTilt = 10, kPeekLeast = 0.6f, kFigure = 180, kLow = 90;
// of the height, as on the game's title: a row of hills is 290 of 480 high and 344 wide, one of clouds 160 and 860
constexpr float kHillsTall = 290 / 480.0f, kHillsWide = 344 / 480.0f, kCloudsTall = 160 / 480.0f, kCloudsWide = 860 / 480.0f;

constexpr float kPass = 14, kFirstPass = 6, kAcross = 4.2f, kFlyLow = 0.3f, kFlyHigh = 0.65f, kSlope = 0.12f, kFlyBob = 10, kFlyLean = 8;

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
    row_scale_ = row / kFigureTall;
    float logo = std::min({kLogoTall * side, spare - row, kLogoWide * w / shape});
    if (logo < least) logo = 0;
    const float slack = std::max(0.0f, h - card_tall - row - logo - (logo > 0 ? 3 : 2) * gap - (row > 0 ? gap : 0)) / 3;
    logo_middle_ = gap + slack + logo / 2;
    card_top_ = std::clamp(gap + slack + (logo > 0 ? logo + gap + slack : slack / 2), 0.0f, std::max(0.0f, h - card_tall));
    logo_wide_ = logo * shape;

    const float row_top = row_scale_ > 0 ? h - gap - kFigureTall * row_scale_ : h;
    std::vector<Place> taken[2];
    for (const Place& p : {left, right})
        if (p.w > 0) taken[0].push_back(p), taken[1].push_back({w - p.right(), p.y, p.w, p.h});
    for (int s = 0; s < 2; s++) spot_[s] = spot({(w - card_wide) / 2, card_top_, card_wide, card_tall}, row_top, taken[s]);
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
    const int n = (int)std::floor((now_ - kFirstPass) / kPass);
    const float into = now_ - kFirstPass - (float)n * kPass;
    const auto who = studio_->flyer();
    if (n < 0 || into >= kAcross || !who) return;
    const auto some = [&](float by) { return std::fmod((float)(n % 1000) * by + 0.5f, 1.0f); };
    const float wide = who->wide * k_, tall = who->tall * k_, way = n % 2 ? -1.0f : 1.0f, x = w_ / 2 + way * (w_ + wide) * (into / kAcross - 0.5f);
    const float y = card_top_ * (kFlyLow + (kFlyHigh - kFlyLow) * some(0.618034f)) + kSlope * (2 * some(0.381966f) - 1) * (x - w_ / 2) + kFlyBob * k_ * std::sin(into * 2 * kPi / 1.2f);
    out.push_back({&who->walk.at(into * kFps), x, y, wide, tall, way * kFlyLean});
}

void Scene::row(std::vector<Sprite>& out) {
    if (row_scale_ <= 0) return;
    const float walk = walked(now_), come = kSpeed * walk, ground = h_ - kGap * k_;
    const int n = last_stop(now_);
    const bool stopped = n >= 0 && now_ - stop_at(n) < kStop;
    while (!row_.empty() && (come - row_.front().start - row_.front().who->wide / 2) * row_scale_ > w_) {
        let_go(row_.front().who);
        row_.pop_front();
    }
    // At first the page fills up from the leader on; then each one comes in from the left, behind the last one.
    for (;;) {
        const float behind = row_.empty() ? come - kLead * w_ / row_scale_ : row_.back().start + row_.back().who->wide / 2 + kSpacing;
        if (behind > come + kSpacing) {
            filled_ = true;
            break;
        }
        auto who = studio_->next_walker();
        if (!who) break;
        const float half = who->wide / 2;
        row_.push_back({who, filled_ ? std::max(behind, come) + half : behind + half, now_});
    }
    for (const Walking& f : row_) {
        const float wide = f.who->wide * row_scale_, tall = f.who->tall * row_scale_, x = (come - f.start) * row_scale_;
        if (x + wide / 2 <= 0) continue;
        const Picture& p = stopped ? f.who->pose.at((now_ - stop_at(n)) * kFps) : f.who->walk.at((walk + f.start) * kFps);
        out.push_back({&p, x, ground + f.who->low * row_scale_ - tall / 2, wide, tall, 0, std::min(1.0f, (now_ - f.since) / kAppear), true});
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
    strip(b.clouds, 0.42f * h_, kCloudsWide * 0.6f * h_, kCloudsTall * 0.6f * h_, (now_ * 0.008f + 0.5f) * h_, 0.5f);
    strip(b.clouds, 0.2f * h_, kCloudsWide * h_, kCloudsTall * h_, now_ * 0.016f * h_, 0.9f);
    strip(b.hills, h_ * (1 - kHillsTall / 2), kHillsWide * h_, kHillsTall * h_, 0, 1);
    peek(out);
    if (logo_wide_ > 0) {
        const float wide = logo_wide_ * (1 + 0.01f * std::sin(now_ * 2 * kPi / 11));
        out.push_back({&b.logo, w_ / 2, logo_middle_ + kBob * k_ * std::sin(now_ * 2 * kPi / 7), wide, wide * (float)b.logo.h / (float)b.logo.w});
    }
    flight(out);
    row(out);
}

}  // namespace art
