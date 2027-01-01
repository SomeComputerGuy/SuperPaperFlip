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
#include <utility>
#include <vector>

#include "device_report.h"
#include "fifo_recording.h"
#include "gx/frame_builder.h"
#include "recomp_table.h"
#include "redraw/buttons.h"
#include "runtime.h"
#include "vk/between.h"
#include "vk/looks.h"
#include "vk/gx_renderer.h"
#include "vk/vk_window.h"
#include "without_window.h"

// there is no code of the game, which crash reports would look up
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

namespace {

uint32_t g_largest_index = 0xFFFFFFFF;

[[noreturn]] void usage() {
    std::fputs("gx_replay <recording.dff> [options]\n"
               "gx_replay --device   what the graphics driver can do\n"
               "  --out <folder>     a picture of each frame: <folder>/<number>.png\n"
               "  --size <w> <h>     of the picture, default 608 480; the game's picture is 608x480\n"
               "  --wide <x> <y>     so many times as much is seen from side to side, and from top to bottom\n"
               "  --filter           the display copy's vertical filter\n"
               "  --six-bits         colours of 6 bits with dithering, as in the console's picture memory\n"
               "  --place <x>        where in a pixel a triangle is looked at, default 7/12; 0.495 is that of Dolphin's software renderer\n"
               "  --loops <n>        plays the recording n times and keeps the last (default 2: the first frame needs the one before)\n"
               "  --look <name> <n>  one of the player's settings for the picture, as smaa 1\n"
               "  --bytes <folder>   the bytes that each copy to a texture has in the game's memory: <folder>/<number of the picture>_<address>.bin\n"
               "  --capture <from> <to> <size>  the game's processor copies these bytes (addresses, hexadecimal) after a copy to <from>\n"
               "                     instead of the bytes that the recording has at <to>\n"
               "  --shaders <which>  general: only those for all states; fast: only those made for one state, waits until they\n"
               "                     are built; stub: these with only one texture, for times; exact: every step rounded as on the console; game (default): as in the game, the general ones until the fast ones are ready\n"
               "  --build-each <n>   draws nothing: builds the fast pipelines of the recording one after the other, from the nth on,\n"
               "                     and prints each before it is built, so that the last line tells where a driver fails\n"
               "  --write-shaders <file>  only that: the finished shaders of all known states, see tools/shaders/known.sh\n"
               "  --depth <form>     24, 24s (with stencil) or float instead of the first of them that the chip has\n"
               "  --buttons <2> <1> <A>  what is printed on the buttons for these three\n"
               "  --window <w> <h>   the size of the pictures that --between makes\n"
               "  --small-indices    as on a graphics chip whose indices have 24 bits (Raspberry Pi 4)\n"
               "  --all-pixels       looks at the empty parts of large layers, too, and at each of several layers\n"
               "  --time <n>         draws each frame n times without a pause and prints how long it takes\n"
               "  --between <n>      makes n - 1 pictures between each two frames, too: <number>_<k>.png; with --time each frame and the one before it in turn\n"
               "  --half             draws only every second frame, so that a picture in between can be compared with the one left out\n",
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

// The console's processor, as far as it takes part: it reads copies of the picture memory.
struct Processor {
    std::string bytes;  // folder
    uint32_t from = 0, to = 0, size = 0;
};

class Builder : public gx::FrameBuilder {
public:
    using FrameBuilder::FrameBuilder;
    std::function<void(const gx::Copy&)> copied;  // after a copy to a texture

private:
    void action(const gx::Registers& r, uint8_t reg, uint32_t value, uint64_t position) override {
        FrameBuilder::action(r, reg, value, position);
        if (reg != gx::bp::kCopy || frame().copies.empty() || frame().complete()) return;
        const gx::Copy c = frame().copies.back();
        if (copied && c.texture != gx::Copies::kNone) copied(c);
    }
};

void play(const std::string& file, const std::string& out, const gfx::GxRenderer::Options& options, const Processor& processor, int loops, int times, int build_from, bool half, VkExtent2D window) {
    FifoRecording recording = FifoRecording::open(file);
    if (std::ifstream lists(file + ".dl"); lists) recording.load_lists(std::string(std::istreambuf_iterator<char>(lists), {}));
    std::printf("%s, %s\n", gfx::gpu_name(), gfx::driver_info());
    if (!gfx::R.features.dualSrcBlend) std::printf("this device lacks dualSrcBlend: draws that blend and write an alpha of their own blend with the wrong one\n");
    gfx::GxRenderer renderer;
    if (options.shaders == gfx::GxPipelines::Shaders::Game || build_from >= 0) renderer.pipelines().build_known();
    RecordedMemory memory(recording.mem1_size(), recording.mem2_size());
    gx::FrameBuilder* builder_place = nullptr;
    int number = 0;
    bool last_loop = false;
    std::vector<gfx::GxPipelines::Key> built;
    std::vector<double> chip_frames, renderer_frames, threads_frames, whole_frames;
    uint64_t waits = 0;
    gx::Frame before;
    std::vector<uint32_t> before_old;
    const auto make_between = [&](const std::string& name) {
        renderer.show();
        const int n = gfx::between::times();
        for (int k = 1; k < n; ++k)
            if (gfx::Screen* const s = gfx::picture_between(float(k) / float(n), window); s && !name.empty()) gfx::dump_texture(s->img, (name + "_" + std::to_string(k) + ".png").c_str(), false, false, &s->part);
    };
    Builder builder(memory.view(), [&](gx::Frame& f) {
        const gx::FrameBuilder& b = *builder_place;
        if (build_from >= 0) {
            for (const gx::DrawCall& d : f.draws) {
                using Key = gfx::GxPipelines::Key;
                const Key key = gfx::GxPipelines::key_of(b.pipelines()[d.pipeline], f.textures[d.textures], false);
                if (std::any_of(built.begin(), built.end(), [&](const Key& k) { return !std::memcmp(&k, &key, sizeof key); })) continue;
                built.push_back(key);
                if (int(built.size()) <= build_from) continue;
                std::printf("pipeline %zu:", built.size() - 1);
                const uint32_t* words = reinterpret_cast<const uint32_t*>(&built.back());
                for (uint32_t i = 0; i < gfx::GxPipelines::kWords; ++i) std::printf(" %x", words[i]);
                std::printf("\n");
                std::fflush(stdout);
                const auto start = std::chrono::steady_clock::now();
                double made_ms = 0;
                const bool good = renderer.pipelines().try_fast(key, made_ms);
                std::printf("pipeline %zu: %s, %.0f ms, of these %.0f ms before the driver\n", built.size() - 1, good ? "good" : "REFUSED", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), made_ms);
            }
            return;
        }
        auto draw = [&] { renderer.draw(f, b.pipelines(), b.vertex_cache().words(), options, !half || !(number & 1)); };
        if (!f.complete()) {  // the first part of a frame, up to a copy that the processor reads
            draw();
            return;
        }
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
            std::vector<double> drawing;
            const double cpu = processor_seconds();
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < times; ++i) {
                clock.begin(uint32_t(i));
                const auto t0 = std::chrono::steady_clock::now();
                if (gfx::between::on() && !before.draws.empty() && !(i & 1)) renderer.draw(before, b.pipelines(), b.vertex_cache().words(), options);
                else draw();
                if (gfx::between::on()) make_between({});
                drawing.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                clock.end(uint32_t(i));
                gfx::flush();
                gfx::prof_frame();  // SUPERPAPERFLIP_GPU_PROFILE=1: the time of each pass, to the log
            }
            gfx::wait_idle();
            const double whole = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / times;
            const double threads = (processor_seconds() - cpu) * 1000 / times;
            f.old_textures = gfx::between::on() ? std::exchange(before_old, std::move(old)) : std::move(old);
            draw();
            const std::vector<double> chip = clock.milliseconds();
            std::sort(drawing.begin(), drawing.end());
            std::printf("frame %d: %zu draw calls, %llu triangles; chip %.2f ms (least %.2f, most %.2f), renderer %.2f ms (least %.2f), all threads %.2f ms, from frame to frame %.2f ms\n", number,
                        f.draws.size(), static_cast<unsigned long long>(f.triangles), median(chip), chip.empty() ? 0 : chip.front(), chip.empty() ? 0 : chip.back(), median(drawing),
                        drawing[0], threads, whole);
            if (chip.empty()) std::printf("  this chip has no clock: its time is not known\n");
            chip_frames.push_back(median(chip));
            renderer_frames.push_back(median(drawing));
            threads_frames.push_back(threads);
            whole_frames.push_back(whole);
        } else {
            if (gfx::between::on() && times) std::swap(before_old, f.old_textures);
            draw();
        }
        if (last_loop && !out.empty()) {
            if (gfx::between::on() && !(half && number & 1)) make_between(out + "/" + std::to_string(number));
            const gfx::GxRenderer::Picture p = gfx::between::on() ? gfx::GxRenderer::Picture{gfx::R.tv.img, gfx::R.tv.part} : renderer.picture();
            gfx::dump_texture(p.image, (out + "/" + std::to_string(number) + ".png").c_str(), false, false, &p.part);
        }
        else gfx::flush();
        if (last_loop && renderer.waits() != waits) std::printf("frame %d: waited %llu times for the bytes of copies\n", number, static_cast<unsigned long long>(renderer.waits() - waits));
        waits = renderer.waits();
        ++number;
        if (gfx::between::on()) before = f, before.new_vertices.clear(), before.new_textures.clear(), before.old_textures.clear();
    });
    builder_place = &builder;
    builder.set_largest_index(std::min(g_largest_index, gfx::R.props.limits.maxDrawIndexedIndexValue));
    builder.set_copy_writer([&](const gx::Copies::Made& c) {
        const uint8_t* bytes = renderer.copy_bytes(c.number);
        for (uint32_t y = 0; y < c.shape.rows; ++y) memory.write(c.shape.address + y * c.shape.stride, {bytes + size_t(y) * c.shape.row_bytes, c.shape.row_bytes});
    });
    builder.copied = [&](const gx::Copy& c) {
        const gx::CopyShape s(c);
        if (last_loop && !processor.bytes.empty()) {
            builder.cpu_will_read(s.address, s.size());
            char name[40];
            std::snprintf(name, sizeof name, "/%d_%08x.bin", number, s.address);
            std::ofstream(processor.bytes + name, std::ios::binary).write(reinterpret_cast<const char*>(memory.view().at(s.address, s.size())), s.size());
        }
        if (processor.size && s.address == processor.from) {
            builder.cpu_will_read(processor.from, processor.size);
            const uint8_t* bytes = memory.view().at(processor.from, processor.size);
            if (!bytes || !memory.view().at(processor.to, processor.size)) {
                std::fputs("--capture: not in memory\n", stderr);
                std::exit(1);
            }
            memory.write(processor.to, std::vector<uint8_t>(bytes, bytes + processor.size));
            builder.memory_written(processor.to, processor.size);
        }
    };
    gx::Parser parser(memory.view(), builder);
    for (int loop = 0; loop < loops; ++loop) {
        last_loop = loop == loops - 1;
        number = 0;
        recording.set_registers(parser.registers());
        for (const FifoRecording::Frame& f : recording.frames()) {
            recording.play(
                f,
                [&](uint32_t address, std::span<const uint8_t> data) {
                    if (memory.same(address, data) || (processor.size && address == processor.to)) return;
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
    if (build_from >= 0) std::printf("all %zu pipelines tried\n", built.size());
    const gfx::GxPipelines::Counts c = renderer.pipelines().counts();
    std::printf("shaders: %u fast ones used, %u built in %.0f ms (slowest %.0f ms); %u general ones built in %.0f ms; %u draws with a general one while the fast one was built, %u waits for one\n",
                c.used, c.fast, c.fast_ms, c.slowest_ms, c.general, c.general_ms, c.general_draws, c.waits);
    if (chip_frames.empty()) return;
    auto worst = [](const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); };
    const std::string name = file.substr(file.find_last_of('/') + 1);
    std::printf("scene %s, %ux%u, slowest of %zu frames: chip %.2f ms, renderer %.2f ms, all threads %.2f ms, from frame to frame %.2f ms\n", name.c_str(), renderer.picture().part.extent.width,
                renderer.picture().part.extent.height, chip_frames.size(), worst(chip_frames), worst(renderer_frames), worst(threads_frames), worst(whole_frames));
}

}  // namespace

int main(int argc, char** argv) {
    std::string file, out;
    int loops = 2, times = 0, build_from = -1;
    bool device = false, half = false;
    VkExtent2D window{};
    Processor processor;
    gfx::GxRenderer::Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&] { return ++i < argc ? argv[i] : (usage(), nullptr); };
        if (a == "--out") out = next();
        else if (a == "--size") {
            options.scale_x = float(std::atof(next()) / 608);
            options.scale_y = float(std::atof(next()) / 480);
        } else if (a == "--wide") options.wide.x = float(std::atof(next())), options.wide.y = float(std::atof(next()));
        else if (a == "--filter") options.copy_filter = true;
        else if (a == "--buttons") {  // what is printed on those for 2, 1 and A
            const std::string two = next(), one = next();
            redraw::buttons::use({two, one, next()});
        } else if (a == "--small-indices") g_largest_index = 0xFFFFFF;
        else if (a == "--six-bits") options.six_bits = true;
        else if (a == "--all-pixels") options.skip_empty = options.join_layers = false;
        else if (a == "--place") options.sample_place = float(std::atof(next()));
        else if (a == "--loops") loops = std::atoi(next());
        else if (a == "--time") times = std::atoi(next());
        else if (a == "--between") gfx::between::set(std::atoi(next()));
        else if (a == "--half") half = true;
        else if (a == "--window") window.width = uint32_t(std::atoi(next())), window.height = uint32_t(std::atoi(next()));
        else if (a == "--build-each") build_from = std::atoi(next());
        else if (a == "--shaders") {
            const std::string which = next();
            using enum gfx::GxPipelines::Shaders;
            if (which != "general" && which != "fast" && which != "game" && which != "stub" && which != "exact") usage();
            options.shaders = which == "general" ? General : which == "fast" ? Fast : which == "stub" ? Stub : which == "exact" ? Exact : Game;
        }
        else if (a == "--depth") {
            const std::string form = next();
            using enum gfx::DepthForm;
            if (form != "24" && form != "24s" && form != "float") usage();
            gfx::choose_depth(form == "24" ? Bits24 : form == "24s" ? Bits24Stencil : Float);
        }
        else if (a == "--look") {  // as in the settings: smaa 1
            const std::string name = next();
            if (!gfx::looks::set(name, std::atoi(next()))) usage();
        }
        else if (a == "--bytes") processor.bytes = next();
        else if (a == "--capture") {
            processor.from = uint32_t(std::strtoul(next(), nullptr, 16));
            processor.to = uint32_t(std::strtoul(next(), nullptr, 16));
            processor.size = uint32_t(std::strtoul(next(), nullptr, 0));
        } else if (a == "--device") device = true;
        else if (a == "--write-shaders") return gfx::GxPipelines::write_known(next()) ? 0 : 1;
        else if (file.empty() && a[0] != '-') file = a;
        else usage();
    }
    if (file.empty() != device || loops < 1 || !(options.scale_x > 0) || !(options.scale_y > 0)) usage();

    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    gfx::init();
    gfx::between::use(true);
    int status = 0;
    if (device) std::fputs(device_report().c_str(), stdout);
    const std::string lacks = device_lacks();
    if (!lacks.empty()) {
        std::printf("\nTHIS DEVICE CANNOT RUN THE RENDERER, it lacks\n%s", lacks.c_str());
        status = 3;
    } else if (!device) {
        play(file, out, options, processor, loops, times, build_from, half, window);
    }
    gfx::wait_idle();
    std::fflush(nullptr);
    end_process(status);  // as the app ends: the threads of the graphics code have no end
}
