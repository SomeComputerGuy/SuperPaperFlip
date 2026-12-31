#include "sprites.h"

#include <cmath>

namespace ui {

ImagePtr Sprites::image(const art::Picture& p) {
    ImagePtr& image = images_[p.id];
    const auto* from = (const uint8_t*)p.pixels.data();
    if (!image) image = Image::straight(p.w, p.h, {from, from + p.pixels.size() * 4});
    return image;
}

void Sprites::draw(Canvas& c) {
    for (const art::Sprite& s : all) {
        ImagePtr image = this->image(*s.picture);
        if (!s.count) {
            c.turned(std::move(image), s.x, s.y, s.w, s.h, s.degrees, (Color)std::lround(255 * s.alpha) << 24 | 0xFFFFFF);
            continue;
        }
        mesh_.clear();
        for (int i = s.from; i < s.from + s.count; i++) {
            const art::Corner& k = corners[(size_t)i];
            mesh_.push_back({k.x, k.y, k.u / (float)image->w, k.v / (float)image->h, (k.colour & 0xFF00FF00) | (k.colour & 0xFF) << 16 | (k.colour >> 16 & 0xFF)});
        }
        c.mesh(std::move(image), mesh_, s.adds);
    }
}

void Sprites::forget(const std::vector<int>& pictures) {
    for (const int id : pictures) images_.erase(id);
}

}  // namespace ui
