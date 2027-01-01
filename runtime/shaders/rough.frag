#version 450
// For a tile of the picture of the movement: x is 1 if what is seen in it moves in different ways, 0 if it can be moved as a whole; y is 1 if
// something in it comes so far that the tiles around it have to look for it, too.
layout(constant_id = 0) const int kTile = 8;
layout(set = 0, binding = 0) uniform isampler2D motion;
layout(push_constant) uniform Picture {
    vec2 size;   // in its pixels
    float cell;  // pixels of it for one of the movement
} picture;
layout(location = 0) out vec2 rough;

const int kNear = 24;  // 1/16 pixels
const int kAround = 2;

void main() {
    ivec2 first = ivec2(gl_FragCoord.xy) * kTile - kAround, low = ivec2(40000), high = -low;
    vec2 texels = vec2(textureSize(motion, 0));
    bool over = false, under = false;  // what is over the scene stays where it is
    for (int y = 0; y < kTile + 2 * kAround; y += 2)  // and the texels around it
        for (int x = 0; x < kTile + 2 * kAround; x += 2) {
            vec2 middle = vec2(first + ivec2(x, y) + 1) / texels;
            ivec4 across = textureGather(motion, middle, 0), down = textureGather(motion, middle, 1);
            bvec4 stays = equal(across, ivec4(32767));
            over = over || any(stays), under = under || !all(stays);
            across = mix(across, ivec4(0), stays), down = mix(down, ivec4(0), stays);
            low = min(low, ivec2(min(min(across.x, across.y), min(across.z, across.w)), min(min(down.x, down.y), min(down.z, down.w))));
            high = max(high, ivec2(max(max(across.x, across.y), max(across.z, across.w)), max(max(down.x, down.y), max(down.z, down.w))));
        }
    rough = vec2(0.0);
    if (!under) return;
    vec2 from = vec2(low) / 16.0, to = vec2(high) / 16.0, place = vec2(first + kAround) * picture.cell, tile = vec2(kTile * picture.cell);
    bool apart = over || any(greaterThan(high - low, ivec2(kNear))), far = any(lessThan(from, -tile)) || any(greaterThan(to, tile));
    bool outside = any(lessThan(place + min(from, 0.0), vec2(0.0))) || (to.x > 0.0 && place.x + tile.x + to.x > picture.size.x) || (to.y > 0.0 && place.y + tile.y + to.y > picture.size.y);
    float most = max(max(-from.x, -from.y), max(to.x, to.y));
    rough = vec2(apart || far || outside, (apart || far) && most > float(kAround) * picture.cell);
}
