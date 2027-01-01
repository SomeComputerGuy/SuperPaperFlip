include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

# A second full-screen window minimizes the first one, for the sake of a display mode that was switched. Wayland never
# switches it. There the page at the start and the game's window are both in full screen for a while, and the page's late
# answer from the compositor would minimize the game.
patch(src/video/SDL_video.c "        if (display->fullscreen_window &&\n            display->fullscreen_window != window) {\n            SDL_MinimizeWindow" "        if (display->fullscreen_window && !SDL_ModeSwitchingEmulated(_this) &&\n            display->fullscreen_window != window) {\n            SDL_MinimizeWindow")

# When the compositor has ended, its answers never come: closing a full-screen window would wait for them for ever, with a whole core.
patch(src/video/wayland/SDL_waylandwindow.c "        WAYLAND_wl_display_roundtrip(window->internal->waylandData->display);" "        if (WAYLAND_wl_display_roundtrip(window->internal->waylandData->display) < 0) {\n            break;\n        }")
