#include <chrono>

#include "../dynres_core.h"
#include "still_picture.h"
#include "vk.h"
#include "vk_window.h"

namespace gfx::still_picture {
namespace {

using Clock = std::chrono::steady_clock;

bool g_on = false;
dynres::BusyUnion g_busy;
struct {
    Image img;
    VkRect2D part{};
    bool srgb = false;
} g_shown;

void exchange_shown() {
    std::swap(R.tv.img, g_shown.img);
    std::swap(R.tv.part, g_shown.part);
    g_shown.srgb = R.tv.srgb.exchange(g_shown.srgb);
}

}  // namespace

bool on() { return g_on; }

void gpu_interval(double start_ns, double end_ns) { g_busy.add(start_ns, end_ns); }

void begin() {
    end_pass();
    g_on = true;
    exchange_shown();
    close_still_picture();
}

Times draw_for(int ms, const std::function<void()>& draw) {
    Times times;
    g_busy.take();
    const Clock::time_point began = Clock::now();
    Clock::time_point last = began;
    do {
        draw();
        close_still_picture();
        const Clock::time_point now = Clock::now();
        times.ms.push_back(std::chrono::duration<float, std::milli>(now - last).count());
        last = now;
    } while (last - began < std::chrono::milliseconds(ms));
    times.gpu_ms = g_busy.take() / 1e6;
    return times;
}

void end() {
    close_still_picture();
    exchange_shown();
    if (g_shown.img.image) retire_image(g_shown.img);
    g_shown = {};
    drop_still_window();
    flush();
    g_on = false;
}

}  // namespace gfx::still_picture
