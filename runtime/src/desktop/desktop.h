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
void look_for_cover();
void close();
void keep_answering(const std::function<void()>& change);
bool event(const SDL_Event& e);
void tick();
float refresh_rate();
}  // namespace windows

namespace controls {
void init();
void event(const SDL_Event& e);
}  // namespace controls

class Stage;
std::unique_ptr<game::Game> setup(Stage& stage, const std::string& path);
bool prepare(Stage& stage, const windows::Options& options, const recomp::Source& source, const std::string& code_dir);
ui::Dialog about();

}  // namespace desktop
