#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <memory>
#include <string>

#include "../game.h"
#include "../ui/dialog.h"
#include "../ui/setup_page.h"

namespace desktop {

namespace windows {
struct Options {
    bool fullscreen = false;
    int width = 1280, height = 720;
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
};
enum class Graphics { None, Software, Card };
Graphics graphics(std::string& name);
bool open(const Options& options);
void show();
bool shown();
bool fullscreen();
void set_fullscreen(bool on);
Options place();
int picture_lines();   // of a 16:9 picture on this display
bool other_shape();    // than 16:9 has the window
// For the menu over the game: the pointer stays while it has the window.
SDL_Window* lend();
void take_back();
void look_for_cover();
void close();
void keep_answering(const std::function<void()>& change);
bool event(const SDL_Event& e);
void tick();
float refresh_rate();
std::vector<int> game_rates();  // pictures of the game a second that the display can show
int game_rate(int wanted);      // the most of them up to the wanted one
}  // namespace windows

class Stage;
std::unique_ptr<game::Game> setup(Stage& stage, const std::string& path);
bool prepare(Stage& stage, const windows::Options& options, const game::Game& game);
ui::Dialog about();
#ifdef __linux__
void watch_display();  // the program ends when the X server is gone or refuses something
#endif

}  // namespace desktop
