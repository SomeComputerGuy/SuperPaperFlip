// Where a moment between the last two pictures has what is seen here, for present.frag and present_plain.frag. Both pictures
// are finished ones; the small pictures of their movement (motion.frag) say how far each thing has come since the one before.
layout(set = 0, binding = 1) uniform sampler2D tex_before;
layout(set = 0, binding = 2) uniform isampler2D motion;
layout(set = 0, binding = 3) uniform isampler2D motion_before;

const int kNear = 24, kLike = 64;  // 1/16 pixels: the same movement, and one that goes on from picture to picture
const ivec2 kNone = ivec2(32767);  // over the scene, where nothing moves; or outside of the picture

ivec2 way_in(isampler2D of, vec2 at) {
    return any(lessThan(at, vec2(0.0))) || any(greaterThanEqual(at, vec2(1.0))) ? kNone : texelFetch(of, ivec2(at * pc.between.xy), 0).xy;
}
bool close(ivec2 a, ivec2 b, int most) { return a.x != kNone.x && all(lessThanEqual(abs(a - b), ivec2(most))); }

// true: it is in the picture before
bool moved(inout vec2 at) {
    ivec2 here = way_in(motion, at);
    if (here == kNone) return false;
    ivec2 way = way_in(motion_before, at);
    if ((here | way) == ivec2(0)) return false;
    vec2 back = pc.between.zw * (1.0 - pc.moment.x), on = pc.between.zw * pc.moment.x;
    // what was here before may still be here; else what has come
    if (way == kNone) way = here;
    ivec2 there = way_in(motion, at + vec2(way) * back);
    if (!close(there, way, kNear)) {
        way = there == kNone ? here : there;
        there = way_in(motion, at + vec2(way) * back);
        if (!close(there, way, kNear)) way = here, there = way_in(motion, at + vec2(way) * back);
    }
    if (close(there, way, kNear)) {
        at += vec2(there) * back;
        return false;
    }
    // something hides it in this picture
    if (there == kNone) there = here;
    if (!close(way_in(motion_before, at - vec2(there) * on), there, kLike)) {
        there = way_in(motion_before, at);
        if (!close(way_in(motion_before, at - vec2(there) * on), there, kLike)) return false;
    }
    at -= vec2(there) * on;
    return true;
}
