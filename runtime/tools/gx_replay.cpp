// SPDX-License-Identifier: MPL-2.0
// Plays a recording of the graphics command stream (fifo_recording.h) through the renderer, without the game and
// without a window: a PNG file for each frame, or the time that a frame takes. Not part of the app. On Android it runs
// from `adb shell`.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "device_report.h"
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
               "gx_replay --device   what the graphics driver can do\n"
               "  --out <folder>     a picture of each frame: <folder>/<number>.png\n"
               "  --size <w> <h>     of the picture, default 608 480; the game's picture is 608x480\n"
               "  --filter           the display copy's vertical filter\n"
               "  --six-bits         colours of 6 bits with dithering, as in the console's picture memory\n"
               "  --place <x>        where in a pixel a triangle is looked at, default 7/12; 0.495 is that of Dolphin's software renderer\n"
               "  --loops <n>        plays the recording n times and keeps the last (default 2: the first frame needs the one before)\n"
               "  --time <n>         draws each frame n times without a pause and prints how long it takes\n",
               stderr);
    std::exit(2);
}

// Times on the graphics chip between two places in the commands, `count` of them.
class Clock {
public:
    explicit Clock(uint32_t count) : count_(count) {
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gfx::R.pd, &n, nullptr);
        std::vector<VkQueueFamilyProperties> queues(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gfx::R.pd, &n, queues.data());
        const uint32_t bits = queues[gfx::R.queueFamily].timestampValidBits;
        if (!bits) return;  // the chip has no clock
        mask_ = bits < 64 ? (uint64_t(1) << bits) - 1 : ~uint64_t(0);
        VkQueryPoolCreateInfo i{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        i.queryType = VK_QUERY_TYPE_TIMESTAMP;
        i.queryCount = 2 * count;
        VK_CHECK(vkCreateQueryPool(gfx::R.device, &i, nullptr, &pool_));
        vkCmdResetQueryPool(gfx::command_buffer(), pool_, 0, 2 * count);
    }
    ~Clock() { vkDestroyQueryPool(gfx::R.device, pool_, nullptr); }
    void begin(uint32_t i) { note(2 * i); }
    void end(uint32_t i) { note(2 * i + 1); }
    // after wait_idle(), sorted; empty without a clock
    std::vector<double> milliseconds() {
        if (!pool_) return {};
        std::vector<uint64_t> t(2 * count_);
        VK_CHECK(vkGetQueryPoolResults(gfx::R.device, pool_, 0, 2 * count_, t.size() * 8, t.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        std::vector<double> ms;
        for (uint32_t i = 0; i < count_; ++i) ms.push_back(double((t[2 * i + 1] - t[2 * i]) & mask_) * gfx::R.props.limits.timestampPeriod / 1e6);
        std::sort(ms.begin(), ms.end());
        return ms;
    }

private:
    void note(uint32_t query) {
        // everything before it is finished: frames that overlap are not counted twice
        if (pool_) vkCmdWriteTimestamp(gfx::command_buffer(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, query);
    }
    uint32_t count_;
    uint64_t mask_ = 0;
    VkQueryPool pool_ = VK_NULL_HANDLE;
};

double median(const std::vector<double>& sorted) { return sorted.empty() ? 0 : sorted[sorted.size() / 2]; }

double processor_seconds() {  // of all threads
    return double(std::clock()) / CLOCKS_PER_SEC;
}

void play(const std::string& file, const std::string& out, const gfx::GxRenderer::Options& options, int loops, int times) {
    FifoRecording recording = FifoRecording::open(file);
    if (std::ifstream lists(file + ".dl"); lists) recording.load_lists(std::string(std::istreambuf_iterator<char>(lists), {}));
    std::printf("%s, %s\n", gfx::gpu_name(), gfx::driver_info());
    if (!gfx::R.features.dualSrcBlend) std::printf("this device lacks dualSrcBlend: draws that blend and write an alpha of their own blend with the wrong one\n");
    gfx::GxRenderer renderer;
    RecordedMemory memory(recording.mem1_size(), recording.mem2_size());
    gx::FrameBuilder* builder_place = nullptr;
    int number = 0;
    bool last_loop = false;
    std::vector<double> chip_frames, renderer_frames, threads_frames, whole_frames;
    gx::FrameBuilder builder(memory.view(), [&](gx::Frame& f) {
        const gx::FrameBuilder& b = *builder_place;
        auto draw = [&] { renderer.draw(f, b.pipelines(), b.vertex_cache().words(), options); };
        if (last_loop && times) {
            // the frame's own work only once: what it brings before, what it drops after the measured ones
            std::vector<uint32_t> old;
            old.swap(f.old_textures);
            draw();
            f.new_vertices.clear();
            f.new_textures.clear();
            Clock clock{uint32_t(times)};
            gfx::wait_idle();
            // one after the other without a pause, or a phone's chip slows down between them
            std::vector<double> processor;
            const double cpu = processor_seconds();
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < times; ++i) {
                clock.begin(uint32_t(i));
                const auto t0 = std::chrono::steady_clock::now();
                draw();
                processor.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                clock.end(uint32_t(i));
                gfx::flush();
            }
            gfx::wait_idle();
            const double whole = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / times;
            const double threads = (processor_seconds() - cpu) * 1000 / times;
            f.old_textures = std::move(old);
            draw();
            const std::vector<double> chip = clock.milliseconds();
            std::sort(processor.begin(), processor.end());
            std::printf("frame %d: %zu draw calls, %llu triangles; chip %.2f ms (least %.2f, most %.2f), renderer %.2f ms (least %.2f), all threads %.2f ms, from frame to frame %.2f ms\n", number,
                        f.draws.size(), static_cast<unsigned long long>(f.triangles), median(chip), chip.empty() ? 0 : chip.front(), chip.empty() ? 0 : chip.back(), median(processor),
                        processor[0], threads, whole);
            if (chip.empty()) std::printf("  this chip has no clock: its time is not known\n");
            chip_frames.push_back(median(chip));
            renderer_frames.push_back(median(processor));
            threads_frames.push_back(threads);
            whole_frames.push_back(whole);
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
    if (chip_frames.empty()) return;
    auto worst = [](const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); };
    const std::string name = file.substr(file.find_last_of('/') + 1);
    std::printf("scene %s, %ux%u, slowest of %zu frames: chip %.2f ms, renderer %.2f ms, all threads %.2f ms, from frame to frame %.2f ms\n", name.c_str(), renderer.picture().width,
                renderer.picture().height, chip_frames.size(), worst(chip_frames), worst(renderer_frames), worst(threads_frames), worst(whole_frames));
}

}  // namespace

int main(int argc, char** argv) {
    std::string file, out;
    int loops = 2, times = 0;
    bool device = false;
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
        else if (a == "--device") device = true;
        else if (file.empty() && a[0] != '-') file = a;
        else usage();
    }
    if (file.empty() != device || loops < 1 || !(options.scale_x > 0) || !(options.scale_y > 0)) usage();

    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    gfx::init();
    int status = 0;
    if (device) std::fputs(device_report().c_str(), stdout);
    const std::string lacks = device_lacks();
    if (!lacks.empty()) {
        std::printf("\nTHIS DEVICE CANNOT RUN THE RENDERER, it lacks\n%s", lacks.c_str());
        status = 3;
    } else if (!device) {
        play(file, out, options, loops, times);
    }
    gfx::wait_idle();
    std::fflush(nullptr);
    end_process(status);  // as the app ends: the threads of the graphics code have no end
}
