// SPDX-License-Identifier: MPL-2.0
#include "map_art.h"

#include <algorithm>
#include <cmath>

namespace hud {

namespace {

constexpr float kPi = 3.14159265f;

}  // namespace

void dot(Raster& to, float x, float y, float r, uint32_t rgb) {
    Outline round;
    constexpr int n = 12;
    for (int i = 0; i < n; i++) {
        const float a = 2 * kPi * (float)i / n, b = 2 * kPi * (float)(i + 1) / n;
        round.push_back({{x, x + r * std::cos(a), x + r * std::cos(b)}, {y, y + r * std::sin(a), y + r * std::sin(b)}});
    }
    to.fill(to.mask(round), rgb);
}

void box(Outline& to, float x, float y, float w, float h) {
    to.push_back({{x, x + w, x + w}, {y, y, y + h}});
    to.push_back({{x, x + w, x}, {y, y + h, y + h}});
}
Outline rounded(const Rect& r, float round) {
    Outline to;
    box(to, r.x + round, r.y, r.w - 2 * round, r.h), box(to, r.x, r.y + round, r.w, r.h - 2 * round);
    constexpr int n = 6;
    for (int corner = 0; corner < 4; corner++) {
        const float x = corner == 1 || corner == 2 ? r.x + round : r.right() - round, y = corner > 1 ? r.y + round : r.bottom() - round;
        for (int i = 0; i < n; i++) {
            const float from = kPi / 2 * ((float)corner + (float)i / n), to_ = from + kPi / 2 / n;
            to.push_back({{x, x + round * std::cos(from), x + round * std::cos(to_)}, {y, y + round * std::sin(from), y + round * std::sin(to_)}});
        }
    }
    return to;
}

float between(const Spot& a, const Spot& b) { return std::hypot(b.x - a.x, b.y - a.y); }
void bar(Outline& to, const Spot& a, const Spot& b, float half) {  // a line with square ends
    const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * half, dy = (b.y - a.y) / far * half;
    const Spot p[4] = {{a.x - dx - dy, a.y - dy + dx}, {a.x - dx + dy, a.y - dy - dx}, {b.x + dx + dy, b.y + dy - dx}, {b.x + dx - dy, b.y + dy + dx}};
    to.push_back({{p[0].x, p[1].x, p[2].x}, {p[0].y, p[1].y, p[2].y}}), to.push_back({{p[0].x, p[2].x, p[3].x}, {p[0].y, p[2].y, p[3].y}});
}
// with its point at `at`, seen from `from`
void tip(Outline& to, const Spot& from, const Spot& at, float size) {
    const float far = std::max(0.01f, between(from, at)), dx = (at.x - from.x) / far * size, dy = (at.y - from.y) / far * size;
    to.push_back({{at.x, at.x - dx - 0.8f * dy, at.x - dx + 0.8f * dy}, {at.y, at.y - dy + 0.8f * dx, at.y - dy - 0.8f * dx}});
}

constexpr uint32_t kLiftDark = 0x1E3350, kLiftBlue = 0x4C78B4, kPipeDark = 0x1C4A20, kPipeGreen = 0x3F9A46, kPipeLight = 0x9CDC96, kDoorDark = 0x4A2C18, kDoorLight = 0xF4C46A;

// Each kind of way has its own look: a lift is a shaft with arrows up and down, a pipe a green tube, a door a bridge from wall to wall,
// a ladder has rungs; where one falls, or where a story takes one, there are dots.
void way(Raster& to, const ChapterLink& l, const std::vector<Spot>& line, float u) {
    const auto stroke = [&](float half, uint32_t rgb) {
        Outline all;
        for (size_t i = 0; i + 1 < line.size(); i++) bar(all, line[i], line[i + 1], half * u);
        to.fill(to.mask(all), rgb);
    };
    const auto along = [&](float step, auto&& each, int fewest = 1) {  // at even distances, from the middle of the first step
        float all = 0, done = 0;
        for (size_t i = 0; i + 1 < line.size(); i++) all += between(line[i], line[i + 1]);
        const int n = std::max(fewest, (int)(all / (step * u)));
        int k = 0;
        for (size_t i = 0; i + 1 < line.size(); i++) {
            const float far = between(line[i], line[i + 1]);
            for (; k < n && ((float)k + 0.5f) * all / (float)n <= done + far + 0.01f; k++) {
                const float t = (((float)k + 0.5f) * all / (float)n - done) / std::max(0.01f, far);
                each(k, Spot{lerp(line[i].x, line[i + 1].x, t), lerp(line[i].y, line[i + 1].y, t)}, line[i], line[i + 1]);
            }
            done += far;
        }
    };
    const Spot& last = line.back();
    const bool one_way = l.what & ChapterLink::OneWay;
    Outline marks;
    switch (l.kind) {
        case ChapterLink::Lift:
            stroke(11, kPaper), stroke(9.5f, kLiftDark), stroke(7.5f, kLiftBlue);
            along(20, [&](int k, const Spot& p, const Spot& a, const Spot& b) {
                const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * 6 * u, dy = (b.y - a.y) / far * 6 * u;
                if (k & 1) tip(marks, {p.x + dx, p.y + dy}, {p.x - dx, p.y - dy}, 10 * u);
                else tip(marks, {p.x - dx, p.y - dy}, {p.x + dx, p.y + dy}, 10 * u);
            }, 2);  // every lift goes both ways
            to.fill(to.mask(marks), 0xFFFFFF);
            return;
        case ChapterLink::Pipe:
            stroke(8, kPaper), stroke(6.5f, kPipeDark), stroke(4.5f, kPipeGreen), stroke(1.2f, kPipeLight);
            break;
        case ChapterLink::Door:
            stroke(6, kDoorDark), stroke(3.5f, kDoorLight);
            break;
        case ChapterLink::Steps:
            stroke(8, kDoorDark), stroke(5.5f, kPaper);
            along(8, [&](int, const Spot& p, const Spot& a, const Spot& b) {
                const float far = std::max(0.01f, between(a, b)), dx = (b.x - a.x) / far * 6 * u, dy = (b.y - a.y) / far * 6 * u;
                bar(marks, {p.x - dy, p.y + dx}, {p.x + dy, p.y - dx}, 1.3f * u);
            });
            to.fill(to.mask(marks), kDoorDark);
            return;
        default:
            along(12, [&](int, const Spot& p, const Spot&, const Spot&) { dot(to, p.x, p.y, 3.4f * u, kPath); });
    }
    if (!one_way && l.kind != ChapterLink::Hole) return;
    const Spot& before = line[line.size() - 2];
    tip(marks, before, last, 17 * u);
    to.fill(to.mask(marks, 2 * u), 0xFFFFFF), to.fill(to.mask(marks), l.kind == ChapterLink::Pipe ? kPipeDark : kPath);
}
// Where a way begins stands what the player looks for there: a door, a pipe's lip, the plate of a lift, rungs, a hole.
std::pair<float, float> mouth_size(ChapterLink::Kind kind) {
    switch (kind) {
        case ChapterLink::Door: return {18, 26};
        case ChapterLink::Pipe: return {24, 24};
        case ChapterLink::Lift: return {19, 26};
        case ChapterLink::Steps: return {16, 26};
        case ChapterLink::Path: return {26, 9};
        default: return {20, 20};
    }
}
void mouth(Raster& to, ChapterLink::Kind kind, const Rect& r, float u) {
    Outline dark, light, more;
    const float x = r.x, y = r.y, w = r.w, h = r.h;
    switch (kind) {
        case ChapterLink::Door:
            box(dark, x, y, w, h), box(light, x + 3 * u, y + 3 * u, w - 6 * u, h - 3 * u), box(more, x + w - 7 * u, y + h / 2, 2.5f * u, 4 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kDoorDark), to.fill(to.mask(light), kDoorLight), to.fill(to.mask(more), kDoorDark);
            return;
        case ChapterLink::Pipe:
            box(dark, x + 3 * u, y, w - 6 * u, h), box(dark, x, y, w, 10 * u), box(light, x + 5 * u, y + 11 * u, w - 10 * u, h - 11 * u), box(light, x + 2 * u, y + 2 * u, w - 4 * u, 6 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kPipeDark), to.fill(to.mask(light), kPipeGreen);
            return;
        case ChapterLink::Lift:
            box(dark, x, y, w, h), tip(light, {x + w / 2, y + h}, {x + w / 2, y + 3 * u}, 8 * u), tip(light, {x + w / 2, y}, {x + w / 2, y + h - 3 * u}, 8 * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kLiftBlue), to.fill(to.mask(light), 0xFFFFFF);
            return;
        case ChapterLink::Steps:
            box(dark, x, y, 3 * u, h), box(dark, x + w - 3 * u, y, 3 * u, h);
            for (int i = 0; i < 4; i++) box(dark, x, y + (3 + 6 * (float)i) * u, w, 2.5f * u);
            to.fill(to.mask(dark, 1.5f * u), kHalo), to.fill(to.mask(dark), kDoorDark);
            return;
        case ChapterLink::Path:
            for (int i = 0; i < 3; i++) dot(to, x + w * ((float)i + 0.5f) / 3, y + h / 2, 3.4f * u, kPath);
            return;
        default:
            dot(to, x + w / 2, y + h / 2, w / 2 + 1.5f * u, kHalo), dot(to, x + w / 2, y + h / 2, w / 2, 0x8C7CC8), dot(to, x + w / 2, y + h / 2, w / 2 - 3.5f * u, 0x241C40);
    }
}

}  // namespace hud
