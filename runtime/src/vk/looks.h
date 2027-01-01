// Edge smoothing (SMAA), paper shadows, colours and sharpness, over the scene before the game draws its counters and texts on it; FSR 1 and the old television, for the whole picture
#pragma once
#include <array>
#include <string>

#include "vk.h"

namespace gfx::looks {

bool set(const std::string& name, int value);  // "smaa", "paper_shadows", "sharpening", "saturation", "brightness", "contrast", "gamma" (percent), "colours_apart" (for whom), "fsr", "old_tv"; false: none of these. Any thread
std::array<int, 10> chosen();  // the values of all
bool over_scene();   // one of them changes the scene
float television();  // how strongly, 0: not at all

// How far the picture at a depth is away: b / (a - depth * steps), or in a view without perspective b * (a - depth * steps).
struct Distance {
    float a = 0, b = 0, steps = 0;
    bool flat = false;
    explicit operator bool() const { return b != 0; }
};
// All that is chosen, on `picture`. It then is `other`, as large and of the same kind, and the other way round, or unchanged.
bool scene(Image& picture, Image& other, Image& depth, const Distance& distance);

struct Enlarged {
    const Image* img = nullptr;
    VkImageView view = VK_NULL_HANDLE;
};
bool enlarges();  // FSR 1 is chosen
constexpr int kBetweenPlaces = 3;  // in turn, with the pictures of between.h
constexpr int kPlaces = 2 + kBetweenPlaces;  // the window; the picture that others are calculated from
Enlarged enlarge(Image& from, const VkRect2D& part, uint32_t width, uint32_t height, int place);

void next_frame();  // gives back what is not used any more

}  // namespace gfx::looks
