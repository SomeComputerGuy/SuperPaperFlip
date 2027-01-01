#version 450
// For a tile of the picture of the movement: 1 if what is seen in it moves in different ways, 0 if it can be moved as a whole.
layout(constant_id = 0) const int kTile = 8;
layout(set = 0, binding = 0) uniform isampler2D motion;
layout(push_constant) uniform Picture {
    vec2 size;   // in its pixels
    float cell;  // pixels of it for one of the movement
} picture;
layout(location = 0) out float rough;

const int kNear = 24;  // 1/16 pixels

void main() {
    ivec2 first = ivec2(gl_FragCoord.xy) * kTile - 1, low = ivec2(40000), high = -low;
    vec2 texels = vec2(textureSize(motion, 0));
    for (int y = 0; y < kTile + 2; y += 2)  // and the row of texels around it
        for (int x = 0; x < kTile + 2; x += 2) {
            vec2 middle = vec2(first + ivec2(x, y) + 1) / texels;
            ivec4 across = textureGather(motion, middle, 0), down = textureGather(motion, middle, 1);
            low = min(low, ivec2(min(min(across.x, across.y), min(across.z, across.w)), min(min(down.x, down.y), min(down.z, down.w))));
            high = max(high, ivec2(max(max(across.x, across.y), max(across.z, across.w)), max(max(down.x, down.y), max(down.z, down.w))));
        }
    rough = 0.0;
    if (low.x == 32767) return;
    vec2 from = vec2(low) / 16.0, to = vec2(high) / 16.0, place = vec2(first + 1) * picture.cell, tile = vec2(kTile * picture.cell);
    bool apart = any(greaterThan(high - low, ivec2(kNear))), far = any(lessThan(from, -tile)) || any(greaterThan(to, tile));
    bool outside = any(lessThan(place + min(from, 0.0), vec2(0.0))) || (to.x > 0.0 && place.x + tile.x + to.x > picture.size.x) || (to.y > 0.0 && place.y + tile.y + to.y > picture.size.y);
    if (apart || far || outside) rough = 1.0;
}
