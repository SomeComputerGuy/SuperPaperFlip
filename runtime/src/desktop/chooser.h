#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <string>
#include <vector>

#include "browse.h"

// Asks for files or a folder while the settings are open: with the window of the system, or with pages of our own where that one cannot be had
namespace desktop::chooser {

using Chosen = std::function<void(const std::vector<std::string>& files)>;

void open(SDL_Window* window, const std::string& title, const std::vector<SDL_DialogFileFilter>& kinds, browse::Question question, Chosen then);  // not Want::File: several files
void folder(SDL_Window* window, const std::string& title, browse::Question question, Chosen then);
void save(SDL_Window* window, const std::string& title, const std::vector<SDL_DialogFileFilter>& kinds, const std::string& name, Chosen then);
void tick();
void forget();

}  // namespace desktop::chooser
