// SPDX-License-Identifier: MPL-2.0
// Plays a recording of the graphics command stream (fifo_recording.h) through the renderer, without the game and
// without a window: a PNG file for each frame, or the time that a frame takes. Not part of the app.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fifo_recording.h"
#include "gx/frame_builder.h"
#include "recomp_table.h"
#include "runtime.h"
#include "vk/gx_renderer.h"
#include "vk/native_window.h"
#include "vk/vk_window.h"

// there is no code of the game, which crash reports would look up
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

#ifndef __ANDROID__
// there is no window
int32_t ANativeWindow_getWidth(ANativeWindow*) { return 0; }
int32_t ANativeWindow_getHeight(ANativeWindow*) { return 0; }
namespace gfx::native_window {
double display_rate() { return 60; }
bool mailbox_never_tears() { return false; }
bool covered(ANativeWindow*) { return false; }
int64_t slept() { return 0; }
#ifdef _WIN32
const char* vulkan_library() { return "vulkan-1.dll"; }
#elif defined(__APPLE__)
const char* vulkan_library() { return "libvulkan.1.dylib"; }
#else
const char* vulkan_library() { return "libvulkan.so.1"; }
#endif
std::vector<const char*> instance_extensions() { return {VK_KHR_SURFACE_EXTENSION_NAME}; }  // the device asks for swapchains
VkResult create_surface(VkInstance, ANativeWindow*, VkSurfaceKHR*) { return VK_ERROR_INITIALIZATION_FAILED; }
VkExtent2D extent(ANativeWindow*, const VkSurfaceCapabilitiesKHR&) { return {}; }
}  // namespace gfx::native_window
#endif

namespace {

[[noreturn]] void usage() {
    std::fputs("gx_replay <recording.dff> [options]\n"
               "  --out <folder>     a picture of each frame: <folder>/<number>.png\n"
               "  --size <w> <h>     of the picture, default 608 480; the game's picture is 608x480\n"
               "  --filter           the display copy's vertical filter\n"
               "  --six-bits         colours of 6 bits with dithering, as in the console's picture memory\n"
               "  --place <x>        where in a pixel a triangle is looked at, default 7/12; 0.495 is that of Dolphin's software renderer\n"
               "  --loops <n>        plays the recording n times and keeps the last (default 2: the first frame needs the one before)\n"
               "  --time <n>         draws each frame n times and prints how long it takes\n",
               stderr);
    std::exit(2);
}

// Time on the graphics chip between two places in the commands.
class Clock {
public:
    Clock() {
        VkQueryPoolCreateInfo i{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        i.queryType = VK_QUERY_TYPE_TIMESTAMP;
        i.queryCount = 2;
        VK_CHECK(vkCreateQueryPool(gfx::R.device, &i, nullptr, &pool_));
    }
    ~Clock() { vkDestroyQueryPool(gfx::R.device, pool_, nullptr); }
    void begin() {
        vkCmdResetQueryPool(gfx::command_buffer(), pool_, 0, 2);
        vkCmdWriteTimestamp(gfx::command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, 0);
    }
    void end() { vkCmdWriteTimestamp(gfx::command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, 1); }
    double milliseconds() {  // after wait_idle()
        uint64_t t[2];
        VK_CHECK(vkGetQueryPoolResults(gfx::R.device, pool_, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        return double(t[1] - t[0]) * gfx::R.props.limits.timestampPeriod / 1e6;
    }

private:
    VkQueryPool pool_ = VK_NULL_HANDLE;
};

}  // namespace

int main(int argc, char** argv) {
    std::string file, out;
    int loops = 2, times = 0;
    gfx::GxRenderer::Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&] { return ++i < argc ? argv[i] : (usage(), nullptr); };
        if (a == "--out") out = next();
        else if (a == "--size") {
            options.scale_x = float(std::atof(next()) / 608);
            options.scale_y = float(std::atof(next()) / 480);
        } else if (a == "--filter") options.copy_filter = true;
        else if (a == "--six-bits") options.six_bits = true;
        else if (a == "--place") options.sample_place = float(std::atof(next()));
        else if (a == "--loops") loops = std::atoi(next());
        else if (a == "--time") times = std::atoi(next());
        else if (file.empty() && a[0] != '-') file = a;
        else usage();
    }
    if (file.empty() || loops < 1 || !(options.scale_x > 0) || !(options.scale_y > 0)) usage();

    FifoRecording recording = FifoRecording::open(file);
    if (std::ifstream lists(file + ".dl"); lists) recording.load_lists(std::string(std::istreambuf_iterator<char>(lists), {}));
    gfx::init();
    std::printf("%s, %s\n", gfx::gpu_name(), gfx::driver_info());
    {
        gfx::GxRenderer renderer;
        Clock clock;
        RecordedMemory memory(recording.mem1_size(), recording.mem2_size());
        gx::FrameBuilder* builder_place = nullptr;
        int number = 0;
        bool last_loop = false;
        gx::FrameBuilder builder(memory.view(), [&](gx::Frame& f) {
            const gx::FrameBuilder& b = *builder_place;
            auto draw = [&] { renderer.draw(f, b.pipelines(), b.vertex_cache().words(), options); };
            if (last_loop && times) {
                // the frame's own work only once: what it brings before, what it drops after the measured ones
                std::vector<uint32_t> old;
                old.swap(f.old_textures);
                draw();
                gfx::wait_idle();
                const gx::Frame whole = f;
                f.new_vertices.clear();
                f.new_textures.clear();
                std::vector<double> chip, processor;
                for (int i = 0; i < times; ++i) {
                    clock.begin();
                    const auto t0 = std::chrono::steady_clock::now();
                    draw();
                    processor.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                    clock.end();
                    gfx::wait_idle();
                    chip.push_back(clock.milliseconds());
                }
                f = whole;
                f.new_vertices.clear();
                f.new_textures.clear();
                f.old_textures = std::move(old);
                draw();
                std::sort(chip.begin(), chip.end());
                std::sort(processor.begin(), processor.end());
                std::printf("frame %d: %zu draw calls, %llu triangles; graphics chip %.2f ms (least %.2f), renderer on the processor %.2f ms (least %.2f)\n", number, f.draws.size(),
                            static_cast<unsigned long long>(f.triangles), chip[chip.size() / 2], chip[0], processor[processor.size() / 2], processor[0]);
            } else {
                draw();
            }
            if (last_loop && !out.empty()) gfx::dump_texture(renderer.picture(), (out + "/" + std::to_string(number) + ".png").c_str(), false, false);
            else gfx::flush();
            ++number;
        });
        builder_place = &builder;
        gx::Parser parser(memory.view(), builder);
        for (int loop = 0; loop < loops; ++loop) {
            last_loop = loop == loops - 1;
            number = 0;
            recording.set_registers(parser.registers());
            for (const FifoRecording::Frame& f : recording.frames()) {
                recording.play(
                    f,
                    [&](uint32_t address, std::span<const uint8_t> data) {
                        if (memory.same(address, data)) return;
                        memory.write(address, data);
                        builder.memory_written(address, uint32_t(data.size()));
                    },
                    [&](std::span<const uint8_t> data) {
                        if (parser.feed(data.data(), data.size())) return;
                        std::fprintf(stderr, "%s\n", parser.error().c_str());
                        std::exit(1);
                    });
            }
        }
    }
    gfx::wait_idle();
    std::fflush(nullptr);
    end_process(0);  // as the app ends: the threads of the graphics code have no end
}
