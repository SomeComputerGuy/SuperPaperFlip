// SPDX-License-Identifier: MPL-2.0
// What the maps draw themselves: the ways between rooms and where they begin.
#pragma once
#include <utility>
#include <vector>

#include "chapter.h"
#include "raster.h"
#include "room_plan.h"

namespace hud {

constexpr uint32_t kHalo = 0xFFFAEB;
struct Spot { float x, y; };

void dot(Raster& to, float x, float y, float r, uint32_t rgb);
void box(Outline& to, float x, float y, float w, float h);
Outline rounded(const Rect& r, float round);
float between(const Spot& a, const Spot& b);
void bar(Outline& to, const Spot& a, const Spot& b, float half);
void tip(Outline& to, const Spot& from, const Spot& at, float size);
void way(Raster& to, const ChapterLink& l, const std::vector<Spot>& line, float u);
std::pair<float, float> mouth_size(ChapterLink::Kind kind);
void mouth(Raster& to, ChapterLink::Kind kind, const Rect& r, float u);

}  // namespace hud
