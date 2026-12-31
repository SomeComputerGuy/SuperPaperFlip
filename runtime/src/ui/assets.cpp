#include "assets.h"

#include <SDL3/SDL.h>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <map>

extern "C" {
struct UiAsset {
    const char *name, *data, *end;
};
extern const UiAsset ui_assets[];
}

namespace ui {
namespace {

ImagePtr png(std::string_view file, Rect* content, Rect* stretch, bool grey = false) {
    SDL_Surface* loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(file.data(), file.size()), true);
    SDL_Surface* s = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(loaded);
    if (!s) return nullptr;
    const int cut = content ? 1 : 0, w = s->w - 2 * cut, h = s->h - 2 * cut;
    const auto* px = (const uint8_t*)s->pixels;
    std::vector<uint8_t> rgba((size_t)w * h * 4);
    for (int y = 0; y < h; y++) memcpy(&rgba[(size_t)y * w * 4], px + (size_t)(y + cut) * s->pitch + cut * 4, (size_t)w * 4);
    for (size_t i = 0; grey && i < rgba.size(); i += 4) rgba[i] = rgba[i + 1] = rgba[i + 2] = (uint8_t)((rgba[i] * 54 + rgba[i + 1] * 183 + rgba[i + 2] * 19) >> 8);
    if (content) {
        const auto marked = [&](int x, int y) {
            const uint8_t* p = px + (size_t)y * s->pitch + x * 4;
            return p[3] > 127 && p[0] < 64;
        };
        const auto span = [&](int n, auto at) {
            int first = 0, last = n;
            while (first < n && !at(first)) first++;
            while (last > first && !at(last - 1)) last--;
            return first < last ? std::pair<float, float>(first, last) : std::pair<float, float>(0, n);
        };
        const auto box = [&](int row, int column) {
            const auto x = span(w, [&](int i) { return marked(i + 1, row); }), y = span(h, [&](int i) { return marked(column, i + 1); });
            return Rect{x.first, y.first, x.second - x.first, y.second - y.first};
        };
        *stretch = box(0, 0);
        *content = box(s->h - 1, s->w - 1);
    }
    SDL_DestroySurface(s);
    return Image::straight(w, h, std::move(rgba));
}

}  // namespace

std::string_view asset(const std::string& name) {
    for (const UiAsset* a = ui_assets; a->name; a++)
        if (name == a->name) return {a->data, (size_t)(a->end - a->data)};
    return {};
}

ImagePtr picture(const std::string& name) {
    static std::map<std::string, ImagePtr> kept;
    const auto it = kept.find(name);
    if (it != kept.end()) return it->second;
    const std::string_view file = asset(name);
    return kept[name] = file.empty() ? nullptr : png(file, nullptr, nullptr);
}

ImagePtr grey_picture(const std::string& name) {
    static std::map<std::string, ImagePtr> kept;
    const auto [it, first] = kept.try_emplace(name);
    if (const std::string_view file = asset(name); first && !file.empty()) it->second = png(file, nullptr, nullptr, true);
    return it->second;
}

ImagePtr jpeg(const std::string& name) {
    const std::string_view file = asset(name);
    int w = 0, h = 0, parts = 0;
    stbi_uc* pixels = stbi_load_from_memory((const stbi_uc*)file.data(), (int)file.size(), &w, &h, &parts, 4);
    if (!pixels) return nullptr;
    auto image = std::make_shared<Image>(w, h, std::vector<uint8_t>(pixels, pixels + (size_t)w * h * 4));
    stbi_image_free(pixels);
    return image;
}

ImagePtr picture_file(const std::string& path, int width) {
    size_t size = 0;
    void* data = SDL_LoadFile(path.c_str(), &size);
    ImagePtr p = data ? png({(const char*)data, size}, nullptr, nullptr) : nullptr;
    SDL_free(data);
    while (p && p->w >= 2 * width && p->h > 1) p = std::make_shared<Image>(*p->smaller());
    return p;
}

NinePatch nine_patch(const std::string& name) {
    static std::map<std::string, NinePatch> kept;
    const auto it = kept.find(name);
    if (it != kept.end()) return it->second;
    NinePatch& p = kept[name];
    const std::string_view file = asset(name);
    Rect stretch;
    if (file.empty() || !(p.image = png(file, &p.content, &stretch))) return p;
    p.left = stretch.x;
    p.top = stretch.y;
    p.right = p.image->w - stretch.right();
    p.bottom = p.image->h - stretch.bottom();
    return p;
}

}  // namespace ui
