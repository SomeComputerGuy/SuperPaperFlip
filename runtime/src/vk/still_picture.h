// While the game stands still, the picture it drew last is drawn again and again, off the screen, to see how long that takes
// (live.cpp, best_settings.cpp). For the graphics thread.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

namespace gfx::still_picture {

struct Times {
    std::vector<float> ms;  // from the end of one picture to the end of the next, drawn without a pause
    double gpu_ms = 0;      // the graphics chip's own work in them, 0 when it has no clock
};

bool on();
void begin();  // puts away the picture that is shown
Times draw_for(int ms, const std::function<void()>& draw);  // `draw` ends with show()
void end();    // brings it back
void gpu_interval(double start_ns, double end_ns);  // of a command buffer (vk_profile.cpp)

}  // namespace gfx::still_picture
