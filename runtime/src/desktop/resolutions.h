#pragma once
#include <vector>

namespace desktop {

constexpr int kLines[] = {0, 480, 720, 1080, 1440, 2160};  // the console's own are 480; 0: as many as the window has

// Those to offer: up to the second one that fills a picture of so many lines, the saved one
// (Android's MenuRules.resolutions) and the device's usual one.
inline std::vector<int> resolutions(int picture_lines, int saved, int usual = 0) {
    std::vector<int> offered;
    int fill = 0;
    for (const int lines : kLines) {
        if (lines && fill == 2 && lines != saved && lines != usual) continue;
        offered.push_back(lines);
        if (lines && fill < 2 && lines >= picture_lines) fill++;
    }
    return offered;
}

}  // namespace desktop
