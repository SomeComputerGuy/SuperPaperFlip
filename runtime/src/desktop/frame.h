// Where a window is and how large, for the same one after a restart. Without SDL's functions, for tests: frame.cpp; what asks SDL: windows.cpp
#pragma once
#include <SDL3/SDL.h>

#include <string>

namespace desktop::windows {

struct Options {
    bool fullscreen = false, maximized = false;
    int width = 1280, height = 720;  // of the normal window, also while it is maximised or in full screen
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
    bool handed_over = false;  // by the program before this one: then the settings do not decide about full screen

    bool placed() const { return x != SDL_WINDOWPOS_CENTERED; }

    void follow(SDL_Window* window);       // often, while it is open
    Options of(SDL_Window* window) const;  // to open the next one there

    struct Now {
        SDL_WindowFlags flags;
        SDL_Rect window;
        Uint64 ms;
    };
    void opened(const Now& now);  // not shown yet
    void follow(const Now& now);
    Options of(const Now& now, const SDL_Rect* display) const;  // the one it is on

    std::string text() const;
    bool take(const char* text);  // false: it is none

private:
    SDL_Rect seen_{};
    Uint64 since_ = 0;
    bool told_ = false;  // SDL, that it was maximised before full screen
};

}  // namespace desktop::windows
