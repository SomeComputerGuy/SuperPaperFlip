// SPDX-License-Identifier: MPL-2.0
// The running game and this device: its pictures go to the windows, its time follows the clock, its Remote is in the
// player's hands. There is one game per process.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "input/controls.h"
#include "vk/gx_renderer.h"

namespace live {

struct Options {
    double fields = 60 * 1000 / 1001.0;  // a second, as in console::Start::pictures; 0: as fast as it goes
    std::function<void()> loaded;     // on the game's thread, when a state takes the place of what was played
    // for tests
    double width = 0, height = 0;                                     // of the pictures, without a window
    gx::Wide wide;                                                    // then
    gfx::GxPipelines::Shaders shaders = gfx::GxPipelines::Shaders::Game;
    std::function<void()> delay;                                      // on the graphics thread, before each piece of the commands
    std::function<void(const uint8_t* data, size_t size)> commands;   // on the game's thread, before the graphics thread has them
    std::function<void(gfx::GxRenderer& renderer)> drawn;             // on the graphics thread, after each picture
};
// Before console::prepare(), with the memory set up.
void connect(const Options& options);
// The graphics thread, after gfx::init(): draws until the end.
void run_graphics();

// The game's thread: writes the picture that is shown as a PNG file, on a thread of its own.
void save_picture(const std::string& path);
uint64_t sent();  // how much of the graphics commands is on its way; for drawn()

input::Controls& controls();  // for the window system
// Finger or mouse at a place of the window, 0 to 1 from its left and from its top.
void point(bool down, float x, float y);

// ---- any thread
uint64_t drawn();  // the pictures of all commands up to there are on the screen
float started();  // 0 to 1: how far the shaders are that have to be there before the first picture
// The height of the pictures in points of a 16:9 screen; 0: as large as they are shown.
void set_lines(int lines);
bool set_look(const std::string& name, int value);  // see vk/looks.h; false: not one of them
void set_redrawn(bool on);  // false: the game's own pictures; the redrawn ones are kept
bool saving();        // the game writes a file: it should not be held now
// What the running game wants to show beside its picture.
enum : uint32_t { kRumbles = 1, kSceneHint = 2, kSceneFast = 4 };
uint32_t news();
uint32_t wait_for_news(uint32_t known);  // until it is something else than that
void pause(bool on);  // the game stands still from its next retrace on
void show_page();     // draws the page over the game (gfx::set_page) as it is now, whether the game runs or not
void look_again();    // states::wanted() or states::holds() has changed
void stop();          // holds it for good; a save that is being written is finished first

}  // namespace live
