// window <-> renderer interface (on Android called from the UI thread through JNI).
#pragma once
#include <chrono>
#include <cstdint>
#include <string>

struct ANativeWindow;

namespace gfx {

// A new window surface (the renderer takes its own reference), or null when the surface is destroyed.
// Returns once the renderer no longer uses the previous window.
void set_window(ANativeWindow* w);

// Where the picture and the second picture go, in window pixels. A zero-sized TV rect means "letterbox to
// the whole window", tv.w < 0 that the picture is not drawn.
struct ScreenRect {
    float x = 0, y = 0, w = 0, h = 0;
};
void set_layout(ScreenRect tv, ScreenRect drc, bool drcVisible);

// The size of the area for the picture in pixels of the window. false: there is no window.
bool picture_area(double& width, double& height);

// The second picture on its own display (the second screen of dual-screen devices): its window
// surface, or null.
void set_drc_window(ANativeWindow* w);
// Is the game's picture shown there as well? (any thread) It costs nothing as long as it is not.
void share_picture(bool on);
bool picture_shared();  // it is there by now

// write the Vulkan pipeline cache to disk (the app is going to the background)
void save_caches();

// performance overlay: {game fps, game frame time avg ms, worst ms, presented fps, frame generation GPU ms}
// over the last second, {game frames so far, their seconds} (any thread)
constexpr int kPerfStats = 9;
void perf_stats(float out[kPerfStats]);
// the running GPU driver's name and version ("" before the renderer started)
const char* driver_info();
const char* gpu_name();
// an installed GPU driver was chosen but couldn't be loaded: the system's runs
bool driver_fallback();

// dynamic resolution's lowest scale, 0 = off (vk_dynres.cpp)
void set_dynamic_resolution_min(float min);
float dynamic_resolution_min();
void hold_dynamic_resolution(bool on);  // the full setting meanwhile; after it dynamic resolution goes on where it was
bool dynamic_resolution_possible();
bool vsync_usual();
bool vsync_off_tears();
bool vsync_matters();
void set_memory_headroom(int mb);  // MB above Android's low-memory line
void set_memory_threshold(int mb);  // Android's low-memory line itself (dynres reads /proc/meminfo against it)

// frame generation settings (the app's menu); applied from the next frame on (any thread)
void request_frame_generation(bool on, const char* dll, bool quality, float flowScale, int multiplier, bool uiDetection);
// how the picture fills its area: 0 original aspect ratio (bars), 1 stretched, 2 filled (cut), 3 more of the game is seen
inline constexpr float kPictureShape = 16.0f / 9;  // of the game, as the television shows it, whatever its number of pixels
void set_tv_aspect(int mode);
int tv_aspect();
void set_game_step(int64_t ns);  // the time between two of the game's frames
bool game_shown();
uint64_t frames_submitted();
uint64_t frames_finished();
bool vsync();
void set_vsync(bool v);
void forget_vsync();              // back to what is usual
void set_vsync_by_rate(int rate);  // on for so many pictures a second as long as the player has not chosen, if the display shows them; 0: off
// ---- frames
void init();  // the device; once, on the render thread
void swap();  // the end of a frame: its picture (show, vk.h) goes to the windows
void flush();      // submit what is recorded
void wait_idle();  // and wait until the GPU has done it
bool picture_wanted();  // a window has nothing to show yet: show_again draws the last picture
void show_again();
uint64_t frame_count();
uint64_t frames_completed();
void wait_frames_completed(uint64_t frames, std::chrono::microseconds longest);
void save_picture(const std::string& path);  // the last picture as a PNG file, between two frames
int pictures_pending();                      // files that are being written

}  // namespace gfx
