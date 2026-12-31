// "Interpolated": pictures between the game's own, made from the last two. A small picture of how far each object moves is
// drawn for the moment wanted (gx/moves.h, a third to an eighth of the size, without the game's shaders), then the finished
// scene is moved along it in one step. The game's own pictures and the game itself are not touched.
#pragma once
#include <cstdint>
#include <vector>

#include "gx/moves.h"
#include "vk.h"

namespace gfx::between {

void set(int times);  // pictures shown for each of the game's: 2 to 4, else none. Any thread; counts from the next picture on
int times();
bool on();

// ---- render thread, in this order for each picture of the game
struct Scene {
    const gx::Frame& frame;
    const std::vector<gx::Pipeline>& pipelines;
    VkBuffer indices;
    VkDeviceSize indices_at;
    VkBuffer vertices;  // the cached ones
    VkDescriptorSetLayout texture_layout;
    const std::vector<VkDescriptorSet>& textures;  // as in the frame
    const std::vector<VkRect2D>& scissors;         // of each view, in the picture
};
// a place for the scene of this picture, before anything is drawn over it; what the last one had is that of the picture before
Image& scene(VkExtent2D size, float lines);  // of the console's whole picture
VkFramebuffer scene_frame(VkRenderPass pass);  // to draw into it
gx::Moves& moves();
void take(const Scene& scene, gx::Moves::Way way, bool covered);
void forget();  // the next picture has none before it

struct Cost { float fixed, sized; };  // ms of the graphics chip for each picture of the game: whatever the resolution, and at 480 lines
Cost cost();
struct Work {  // is timed; `sized`: it follows the resolution
    explicit Work(bool sized);
    ~Work();
    int span;
};

struct Timed {  // the processor's part, for the log
    Timed();
    ~Timed();
    int64_t began;
};

bool ready();  // this picture and the one before lead into each other, and the commands are still open
// The picture at `time` (0: the one before, 1: this one), `whole`: the finished one. It
// stays as it is until the same `place` (0 or 1) and `n` come again.
Screen& make(int place, int n, float time, Screen& whole);

void next_frame();

}  // namespace gfx::between
