// SPDX-License-Identifier: MPL-2.0
#include "live.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "best_settings.h"
#include "crash_info.h"
#include "field_rate.h"
#include "guest_map.h"
#include "gx/pipe.h"
#include "gx/regs.h"
#include "gx/thread.h"
#include "hardware.h"
#include "last_pictures.h"
#include "platform.h"
#include "runtime.h"
#include "slow_play.h"
#include "states.h"
#include "system/aside.h"
#include "system/devices.h"
#include "system/disc_reader.h"
#include "system/machine.h"
#include "system/map_hold.h"
#include "system/mods.h"
#include "system/rate.h"
#include "system/scenes.h"
#include "system/state.h"
#include "system/threads.h"
#include "vk/between.h"
#include "vk/looks.h"
#include "vk/lsfg.h"
#include "vk/still_picture.h"
#include "vk/vk.h"
#include "vk/vk_vsync.h"
#include "vk/vk_window.h"

namespace live {
namespace {

using Clock = std::chrono::steady_clock;
constexpr float kWidth = 608, kHeight = 480;         // of the game's picture
constexpr double kShape = gfx::kPictureShape;
constexpr uint32_t kLongestSave = 900;               // sixtieths that a pause waits for one
constexpr uint32_t kSaveSteps = 10;                  // sixtieths between the steps of a save
constexpr auto kLongestStop = std::chrono::seconds(3), kLongestWriting = std::chrono::seconds(60);
constexpr int kFaster = 8;                           // a scene, at most
constexpr auto kFastPicture = std::chrono::milliseconds(50);  // then the time between two pictures that are shown

Options g_options;
std::atomic<uint64_t> g_display{0};
std::unique_ptr<gx::GraphicsThread> g_graphics;
std::unique_ptr<gx::Pipe> g_pipe;
std::unique_ptr<gfx::GxRenderer> g_renderer;
input::Controls g_controls;
std::atomic<bool> g_drawn{false};  // there was a picture
std::atomic<float> g_started{0};
std::atomic<int> g_lines{0};
std::atomic<bool> g_saving{false}, g_redrawn{true}, g_stands{false}, g_slow{false};
std::atomic<uint32_t> g_news{0};

std::mutex g_mutex;
std::condition_variable g_changed;
bool g_paused = false, g_stopping = false, g_stopped = false;

// Where the time goes, for the log. The sums are in milliseconds.
struct Times {
    double sum = 0, most = 0;
    void add(Clock::duration d) {
        const double ms = std::chrono::duration<double, std::milli>(d).count();
        sum += ms, most = std::max(most, ms);
    }
};
constexpr uint32_t kReportFields = 300;
struct { Times work, signals, queue; Clock::duration waited{}; } g_game;  // the game's thread
struct { Times build, draw; Clock::duration drew{}; uint32_t pictures = 0; } g_draw;  // the graphics thread

// For last_play()
struct PlayedWith {
    int rate = 0, between = 0, aspect = 0;
    double width = 0, height = 0;  // of the area for the picture
    gfx::GxRenderer::Options options;
    decltype(gfx::looks::chosen()) looks{};
    bool operator==(const PlayedWith&) const = default;
};
std::mutex g_play_mutex;
LastPictures g_played;  // all with g_played_with and at one place
PlayedWith g_played_with;
std::atomic<uint64_t> g_game_us{0};  // that the game's thread has worked
std::atomic<uint32_t> g_place{0};    // another number for each room that was entered; 0: none is open
std::atomic<bool> g_stood{false};    // since the last picture
std::atomic<bool> g_pausing{false};  // from the wish on: stopping the game slows the last pictures

gx::Memory memory() { return {ppc_ptr(guestmap::kTextBase), guestmap::kTextSize, ppc_ptr(guestmap::kMem2Base), guestmap::kMem2Size}; }

// ---- graphics thread

// How much more than the game's picture is seen in an area of this size. The game's rooms have an end: not without limits.
gx::Wide seen(double width, double height) {
    constexpr double kWidest = 2.4, kTallest = 4.0 / 3;
    if (gfx::tv_aspect() != 3 || std::abs(width - height * 16 / 9) <= width / 100) return {};
    const double more = std::clamp(width / height, kTallest, kWidest) / kShape;
    return {(float)std::max(more, 1.0), (float)std::max(1 / more, 1.0)};
}

gfx::GxRenderer::Options size_of_picture() {
    double w = 0, h = 0;
    gfx::GxRenderer::Options o;
    o.shaders = g_options.shaders;
    o.redrawn = g_redrawn;
    const int lines = g_lines;
    const bool area = gfx::picture_area(w, h);
    if (g_options.width && !lines) {
        o.wide = g_options.wide;
        o.scale_x = (float)(g_options.width / kWidth), o.scale_y = (float)(g_options.height / kHeight);
    } else if (lines || area) {
        o.wide = area ? seen(w, h) : g_options.wide;
        const double shape = kShape * o.wide.x / o.wide.y;
        // unless the player chose another size, it fills the area without a second change of size; 480 lines are the console's own pictures
        const double height = lines ? lines * o.wide.y : std::min(w, h * shape) / shape, width = lines == kHeight ? kWidth * o.wide.x : height * shape;
        o.scale_x = (float)(std::round(width) / kWidth), o.scale_y = (float)(std::round(height) / kHeight);
    }
    o.copy_filter = lines == kHeight || (o.scale_x == 1 && o.scale_y == 1);  // the console's slight blur; larger pictures stay sharp
    mods::set_seen(o.wide.x, o.wide.y);
    return o;
}

// Dynamic resolution (vk/vk_dynres.cpp): what this picture is drawn with of the chosen size.
void adapt(gfx::GxRenderer::Options& o) {
    const float setting = o.scale_y * kHeight / o.wide.y / 720, factor = gfx::dynres_scale(setting, frame_rate()) / setting;
    if (factor >= 1) return;
    o.scale_x = std::round(o.scale_x * factor * kWidth) / kWidth, o.scale_y = std::round(o.scale_y * factor * kHeight) / kHeight;
}

PlayedWith played_with() {
    PlayedWith p{frame_rate(), gfx::between::times(), gfx::tv_aspect()};
    if (gfx::fg::loaded()) p.between = -gfx::fg::config().multiplier;
    gfx::picture_area(p.width, p.height);
    p.options = size_of_picture();
    p.looks = gfx::looks::chosen();
    return p;
}

void note_played() {
    static Clock::time_point last{};
    static uint64_t worked = 0;
    static uint32_t before = 0, waits = 0;
    const auto now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - std::exchange(last, now)).count();
    const uint64_t us = g_game_us;
    const double game = (double)(us - std::exchange(worked, us)) / 1000;
    const uint32_t shaders = g_renderer->pipelines().counts().waits, place = g_place;
    const bool waited = std::exchange(waits, shaders) != shaders;  // happens once, says nothing about the settings
    const bool fast = scenes::fast(), stood = g_stood.exchange(false) || g_pausing || fast, moved = std::exchange(before, place) != place;
    g_slow = slow_play::on_picture(place && !stood && !(scenes::state() & scenes::kHint), frame_rate());
    const PlayedWith with = played_with();
    const std::lock_guard<std::mutex> lock(g_play_mutex);
    if (g_played_with != with || moved || !place) g_played.clear(), g_played_with = with;
    else if (!stood && !waited && ms <= 1000) g_played.add(ms, game);
}

void draw(const gx::Frame& frame, const gx::FrameBuilder& builder) {
    static gfx::GxRenderer::Options options;
    static bool whole = true;  // the last one ended a picture: only then the size may change
    const auto began = Clock::now();
    if (whole) options = size_of_picture(), adapt(options);
    whole = frame.complete();
    g_renderer->draw(frame, builder.pipelines(), builder.vertex_cache().words(), options);
    if (whole) {
        if (g_options.drawn) g_options.drawn(*g_renderer);
        static Clock::time_point shown{};
        if (!scenes::fast() || began - shown >= kFastPicture) {
            g_renderer->show();
            gfx::swap();
            shown = began;
        }
        note_played();
        g_drawn = true;
    }
    const auto took = Clock::now() - began;
    g_draw.drew += took;
    if (!platform::detailed_log() || !whole) return;
    g_draw.draw.add(g_draw.drew), g_draw.drew = {};
    if (++g_draw.pictures < kReportFields) return;
    const auto counts = g_renderer->pipelines().counts();
    LOG("[live] last %u pictures: renderer %.2f ms (most %.2f); shaders: %u draws with a general one so far, %u waits; %llu waits for copies", g_draw.pictures, g_draw.draw.sum / g_draw.pictures, g_draw.draw.most,
        counts.general_draws, counts.waits, (unsigned long long)g_graphics->waits_for_copies());
    g_draw.draw = {}, g_draw.pictures = 0;
}

// ---- the game's thread

void wait_for_signals() {
    const auto began = Clock::now();
    g_graphics->wait_for_signals();
    g_game.waited += Clock::now() - began;
}

bool file_open() {
    if (console::nand::on_its_way()) return true;
    for (const auto& f : console::machine.ios.files)
        if (f.path[0] && f.mode & 2 && std::string(f.path).find("/dev/") != 0) return true;
    return false;
}

void tell() {
    const uint32_t scene = scenes::state(), now = (console::machine.remote.motor ? kRumbles : 0) | (scene & scenes::kHint ? kSceneHint : 0) | (scene & scenes::kFast ? kSceneFast : 0) | (g_slow ? kSlow : 0) | (gfx::between::trouble() != gfx::between::Trouble::None ? kNoneBetween : 0) | (disc_lost() ? kDiscLost : 0) | (gfx::fg::untold() ? kLosslessFailed : 0);
    if (g_news.exchange(now) != now) g_news.notify_all();
}

void rest() {
    static uint32_t quiet = kSaveSteps;
    quiet = file_open() ? 0 : std::min(quiet, 1000u) + 1;
    g_saving = g_drawn && quiet <= kSaveSteps;
    std::unique_lock<std::mutex> lock(g_mutex);
    const bool paused = g_paused || disc_lost();
    lock.unlock();
    states::played(paused);
    lock.lock();
    // a state is taken or loaded at the next function of the game, which then comes back here
    // a pause lets the game finish the save that it is writing
    static uint32_t late = 0;
    late = paused && quiet <= kSaveSteps ? late + 1 : 0;
    const bool writes = late && late < kLongestSave;
    const auto goes_on = [writes] { return writes || states::wanted() || g_stopping || (!g_paused && !disc_lost() && !states::holds()); };
    if (!goes_on()) {
        lock.unlock();
        if (disc_lost()) tell();  // the usual place is behind the rest
        g_graphics->wait_until_drawn(g_graphics->position());
        g_stands = true;
        lock.lock();
        while (!goes_on()) {
            if (!gfx::picture_wanted()) {
                g_changed.wait(lock, [&] { return goes_on() || gfx::picture_wanted(); });
                continue;
            }
            lock.unlock();
            g_graphics->run_there(gfx::show_again);
            lock.lock();
            g_changed.wait_for(lock, std::chrono::milliseconds(20), goes_on);  // the window may not take a picture yet
        }
        g_stands = false;
        lock.unlock();
        best_settings::stop();
        lock.lock();
        g_changed.wait(lock, goes_on);
        g_controls.forget_movement();
        g_stood = true;
    }
    if (quiet <= kSaveSteps) return;
    if (states::wanted() && !g_stopping) return console::at_next_function(states::carry_out);
    if (g_stopping) {
        g_stopped = true;
        g_changed.notify_all();
        g_changed.wait(lock, [] { return false; });
    }
}

// The places where the game waits for the clock of this device: a picture stays as long as the console shows it, or a part of that with
// pictures between (rate.h). What takes too long delays the game, and it does not hurry afterwards.
Clock::time_point g_due{};  // of the last retrace
std::chrono::nanoseconds field_time() {
    const double rate = field_rate((double)console::kTicksPerSecond / console::machine.video.field_ticks, gfx::refresh_clock::rate());
    return std::chrono::nanoseconds((int64_t)(1e9 / rate / (scenes::fast() ? kFaster : 1)));
}

void pace() {
    if (!g_options.paced || !g_drawn) return;  // the start shows nothing
    gfx::set_game_step((int64_t)(1e9 / field_rate(frame_rate() * 1000.0 / 1001, gfx::refresh_clock::rate())));
    const auto now = Clock::now();
    const auto field = field_time();
    g_due += field;
    if (now >= g_due + field) g_due = now;
    else std::this_thread::sleep_until(g_due);
}

// The game waits for the disc until its next picture is due and goes on without the data then, as on the console, whose drive is slow as well.
Clock::time_point disc_until() { return g_options.paced && g_drawn ? g_due + field_time() : Clock::time_point::max(); }

// No more than the last two pictures may wait to be drawn.
void wait_for_drawing() {
    static uint64_t before[2] = {};
    const uint64_t here = g_graphics->position();
    g_graphics->wait_until_drawn(before[0]);
    before[0] = before[1], before[1] = here;
}

void before_picture(int part, int parts) {
    const auto came = Clock::now();
    wait_for_drawing();
    if (g_options.paced && g_drawn) std::this_thread::sleep_until(g_due + field_time() * part / parts);
    g_game.waited += Clock::now() - came;
}

// a crash log says where the player was
void note_room() {
    static std::string last;
    std::string now = mods::where();
    if (now.empty() || now == last) return;
    LOG("[live] room %s", now.c_str());
    crash_info::set("room", last = std::move(now));
}

void retrace(uint32_t fields) {
    static Clock::time_point went_on = Clock::now();
    const auto came = Clock::now();
    wait_for_drawing();
    const auto waited = std::exchange(g_game.waited, {}), worked = came - went_on - waited;
    g_game_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(worked).count();
    if (platform::detailed_log()) {
        g_game.work.add(worked), g_game.signals.add(waited), g_game.queue.add(Clock::now() - came);
        if (fields % kReportFields == 0) {
            LOG("[live] field %u, last %u: game %.2f ms (most %.2f), waits for reports %.2f ms (most %.2f), for the drawing %.2f ms (most %.2f)", fields, kReportFields, g_game.work.sum / kReportFields, g_game.work.most,
                g_game.signals.sum / kReportFields, g_game.signals.most, g_game.queue.sum / kReportFields, g_game.queue.most);
            g_game = {};
        }
    }
    rest();
    scenes::after_field();
    note_room();
    g_place = scenes::state() & scenes::kInRoom ? scenes::rooms_entered() + 1 : 0;
    tell();
    pace();
    went_on = Clock::now();
}

// ---- save states

// the parts of gx::GraphicsThread::State that always have the same size; the palettes and the preloaded textures follow
struct FixedState {
    gx::Registers registers;
    gx::Copy last_picture;
    gx::BoundingBox::State box;
};
static_assert(std::is_trivially_copyable_v<FixedState>);
constexpr size_t kPalettes = 32768;

bool save_graphics(std::vector<uint8_t>& out, std::string& why) {
    gx::GraphicsThread::State s;
    if (!g_graphics->save_state(s)) return why = "the game is in the middle of a picture", false;
    const FixedState fixed{s.registers, s.last_picture, s.box};
    out.assign((const uint8_t*)&fixed, (const uint8_t*)&fixed + sizeof fixed);
    out.insert(out.end(), s.palettes.begin(), s.palettes.end());
    out.insert(out.end(), s.preloaded.begin(), s.preloaded.end());
    return true;
}

bool graphics_fit(const std::vector<uint8_t>& part) {
    const size_t least = sizeof(FixedState) + kPalettes;
    return part.size() == least || part.size() == least + gx::PreloadedTextures::kBytes;
}

void load_graphics(const std::vector<uint8_t>& part, void (*memory)()) {
    if (g_options.loaded) g_options.loaded();
    scenes::stop();
    {
        const std::lock_guard<std::mutex> lock(g_play_mutex);
        g_played.clear();  // that was another place
    }
    mods::state_loaded();
    FixedState fixed;
    memcpy((void*)&fixed, part.data(), sizeof fixed);
    const auto palettes = part.begin() + sizeof fixed;
    g_graphics->load_state({fixed.registers, fixed.last_picture, fixed.box, {palettes, palettes + kPalettes}, {palettes + kPalettes, part.end()}}, memory);
}

}  // namespace

void connect(const Options& options) {
    g_options = options;
    gx::GraphicsThread::Host host;
    host.draw = draw;
    host.copy_bytes = [](uint32_t number) { return g_renderer->copy_bytes(number); };
    host.signal = [](uint8_t reg, uint32_t value, const gx::BoundingBox::Box& b) {
        const console::DrawnBox box{b.left, b.right, b.top, b.bottom};
        if (reg == gx::bp::kDrawDone && !(value & 2)) return;
        console::graphics_signal(reg == gx::bp::kDrawDone ? console::kDrawn : reg == gx::bp::kToken ? value & 0xFFFF : (value & 0xFFFF) | console::kWithInterrupt, box);
    };
    host.stays = console::aside::stays;
    host.delay = options.delay;
    g_graphics = std::make_unique<gx::GraphicsThread>(memory(), std::move(host));
    g_pipe = std::make_unique<gx::Pipe>([](const uint8_t* data, size_t size) {
        if (g_options.commands) g_options.commands(data, size);
        g_graphics->commands(data, size);
    }, ppc_ptr(guestmap::kTextBase));
    hardware::connect(g_pipe.get());
    console::g_before_signals = wait_for_signals;
    console::g_cache_written = [](uint32_t address, uint32_t size) { g_graphics->memory_written(address, size); };
    console::g_cache_dropped = [](uint32_t address, uint32_t size) { g_graphics->will_read(address, size); };
    console::g_picture_copied = [](uint32_t to, uint32_t from, uint32_t size) { return g_graphics->copied(to, from, size); };
    console::g_graphics_part = {save_graphics, graphics_fit, load_graphics};
    console::g_on_retrace = retrace;
    console::disc_reader::g_on_lost = [] {  // the game may stand still already
        g_news |= kDiscLost;
        g_news.notify_all();
    };
    console::disc_reader::g_until = disc_until;
    rate::g_before_picture = before_picture;
    console::g_player = [](uint64_t time) { return scenes::read(map_hold::read(g_controls.read(time))); };
}

void run_graphics() {
    platform::set_thread_name("graphics");
    platform::set_thread_high_priority();
    platform::prefer_big_cores();
    g_renderer = std::make_unique<gfx::GxRenderer>();
    g_graphics->set_largest_index(gfx::R.props.limits.maxDrawIndexedIndexValue);
    const auto began = Clock::now();
    if (g_options.shaders == gfx::GxPipelines::Shaders::Game) g_renderer->pipelines().build_known([](float done) { g_started = done; });
    LOG("[live] the known shaders took %.1f s", std::chrono::duration<double>(Clock::now() - began).count());
    if (!g_graphics->run()) fatal("graphics commands: %s", g_graphics->error().c_str());
}

input::Controls& controls() { return g_controls; }

float started() { return g_started; }

void point(bool down, float x, float y) {
    double w = 0, h = 0;
    if (!down) return g_controls.touch(false, 0, 0);
    if (!gfx::picture_area(w, h)) return;
    // the picture lies in the middle, as gfx::set_tv_aspect() says
    const int aspect = gfx::tv_aspect();
    const gx::Wide more = seen(w, h);
    const double shape = kShape * more.x / more.y, all = aspect == 2 ? std::max(w, h * shape) : std::min(w, h * shape);
    const double width = aspect == 1 ? w : all / more.x, height = aspect == 1 ? h : all / shape / more.y;
    g_controls.touch(true, (float)((2 * x - 1) * w / width), (float)((2 * y - 1) * h / height));
}

void set_lines(int lines) { g_lines = lines; }
void set_redrawn(bool on) { g_redrawn = on; }
bool set_look(const std::string& name, int value) { return gfx::looks::set(name, value); }

bool saving() { return g_saving; }

uint32_t news() { return g_news; }

uint32_t wait_for_news(uint32_t known) {
    g_news.wait(known);
    return g_news;
}
uint64_t sent() { return g_graphics->position(); }
uint64_t drawn() { return g_drawn ? g_graphics->drawn() : 0; }

void pause(bool on) {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_paused = g_pausing = on;
    g_changed.notify_all();
}

bool disc_lost() { return console::disc_reader::lost(); }

void disc_back() {
    console::disc_reader::again();
    if (g_news.fetch_and(~kDiscLost) & kDiscLost) g_news.notify_all();
    look_again();
}

bool stands_still() { return g_stands; }

void show_page() { g_graphics->run_soon(gfx::show_page); }

int frame_rate() { return rate::wanted(); }

void set_display(int width, int height) { g_display = (uint64_t)width << 32 | (uint32_t)height; }

double display_lines() {
    double w = g_options.width, h = g_options.height;
    if (const uint64_t own = g_display; own && !w) w = (double)(own >> 32), h = (double)(uint32_t)own;
    if (!w && !gfx::picture_area(w, h)) return kHeight;
    return std::min(w, h * kShape) / kShape;
}

Play last_play() {
    const PlayedWith now = played_with();
    const std::lock_guard<std::mutex> lock(g_play_mutex);
    if (g_played_with != now || !g_played.enough()) return {};
    Play p{true, g_played.steady(), g_played.game(), now.between && gfx::gpu_timestamps()};
    if (now.between > 0) p.between_fixed_ms = gfx::between::cost().fixed, p.between_sized_ms = gfx::between::cost().sized;
    else if (now.between) p.between_fixed_ms = gfx::fg::gpu_ms();  // works on the window's picture
    return p;
}

Kept keep_picture() {
    Kept kept = Kept::No;
    g_graphics->run_there([&] {
        g_graphics->draw_again([&](const gx::Frame& frame, const gx::FrameBuilder&) {
            const int more = (int)(g_renderer->sized_bytes() >> 20), room = gfx::memory_room();
            if (room >= 0 && room < gfx::memory_line() + more) {
                LOG("[best] no memory to keep the picture: %d MB, %d MB free, %d stay free", more, room, gfx::memory_line());
                kept = Kept::NoMemory;
                return;
            }
            gfx::still_picture::begin();
            g_renderer->keep(frame);
            LOG("[best] the last picture is drawn again: %zu draws, %d MB kept", frame.draws.size(), more);
            kept = Kept::Yes;
        });
    });
    return kept;
}

PictureTimes draw_picture_for(int ms) {
    PictureTimes times;
    g_graphics->run_there([&] {
        const auto draw = [&](const gx::Frame& frame, const gx::FrameBuilder& builder) {
            g_renderer->draw_again(frame, builder.pipelines(), builder.vertex_cache().words(), size_of_picture());
            g_renderer->show();
        };
        auto [each, gpu_ms] = gfx::still_picture::draw_for(ms, [&] { g_graphics->draw_again(draw); });
        times = {std::move(each), gpu_ms, !g_renderer->pipelines().busy(), g_renderer->sized_bytes()};
    });
    return times;
}

void bring_picture_back() {
    g_graphics->run_there([] {
        g_renderer->bring_back();
        gfx::still_picture::end();
        LOG("[best] the picture is as the game left it");
    });
}

void look_again() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_changed.notify_all();
}

void save_picture(const std::string& path) {
    g_graphics->run_there([&] { gfx::save_picture(path); });
}

void stop() {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_stopping = true;
    g_changed.notify_all();
    // the drawing goes on as long as the game does, which may wait for it
    const auto stopped = [] { return g_stopped; };
    if (g_changed.wait_for(lock, kLongestStop, stopped) || (g_saving && g_changed.wait_for(lock, kLongestWriting, stopped))) g_graphics->stop();
    else LOG("[live] the game did not stop%s", g_saving ? ": its save is not written yet" : "");
}

}  // namespace live
