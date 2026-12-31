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
    bool fullscreen = false, maximized = false;
    int width = 1280, height = 720;
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
};
SDL_Window* make(const Options& options, SDL_WindowFlags flags);  // at its place at once: moved to a display of another scale it would change its size
enum class Graphics { None, Software, Card };
Graphics graphics(std::string& name);
bool open(const Options& options);
void show();
bool shown();
bool fullscreen();
void set_fullscreen(bool on);
void match_display_soon(Uint64 ms);  // to the resolution of the game (display_mode.h)
void keep_shown(bool on);            // while a window of the system asks for a file
Options place();                     // to open it there again; in full screen the size and place are those before
Options place_of(SDL_Window* window, Options before);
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
void tell_display();  // its real size, for live::display_lines()
SDL_Window* game();
SDL_Renderer* renderer(SDL_Window* window);  // for a note over the game
}  // namespace windows

class Stage;
std::unique_ptr<game::Game> setup(Stage& stage, const std::string& path);
bool prepare(Stage& stage, const windows::Options& options, const game::Game& game);  // false: the end, or without the option "game" another copy
ui::Dialog about();
#ifdef __linux__
void watch_display();  // the program ends when the X server is gone or refuses something
#endif

}  // namespace desktop
