#include "profiles.h"

#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "options.h"

namespace desktop::profiles {
namespace {

enum Profile { kCustom, kRaspberryPi4, kOrangePi5 };

const std::vector<std::pair<const char*, int>> kProfiles[] = {
    {},
    // Its chip needs 9 ms for a picture of 480 lines and 32 ms for one of 720; its driver takes minutes to get ready for redrawing.
    {{"res_lines", 480}, {"redrawn", 0}},
    // 7 ms for one of 1440 lines, 16 ms for one of 2160
    {{"res_lines", 1440}, {"redrawn", 1}},
};

Profile this_device() {
#ifdef __linux__
    std::ifstream in("/proc/device-tree/compatible", std::ios::binary);
    // the names of the board and of its chip, each with a 0 at its end
    const std::string names = std::string(1, '\0') + std::string(std::istreambuf_iterator<char>(in), {});
    const auto has = [&](const std::string& start) { return names.find('\0' + start) != names.npos; };
    if (has("brcm,bcm2711")) return kRaspberryPi4;  // the 400 and the compute module, too
    if (has("xunlong,orangepi-5")) return kOrangePi5;
#endif
    return kCustom;
}

}  // namespace

void first_start() {
    if (options::empty()) as_new();
}

void as_new() {
    const Profile device = this_device();
    if (device == kCustom) return;
    for (const auto& [name, value] : kProfiles[device]) options::set(name, value);
    options::set("profile", device);
}

int usual(const char* option, int otherwise) {
    const int profile = options::number("profile", kCustom);
    if (profile > kCustom && profile < (int)std::size(kProfiles))
        for (const auto& [name, value] : kProfiles[profile])
            if (std::string_view(name) == option) return value;
    return otherwise;
}

void reset_picture() {
    for (const char* name : {"res_lines", "dyn_res", "match_display", "tv_aspect", "frame_rate", "between", "fg_risk_ok", "vsync", "smaa", "fsr", "paper_shadows", "old_tv", "sharpening", "saturation", "brightness", "contrast", "gamma", "colours_apart", "record_thread"}) options::forget(name);
    for (const auto& [name, value] : kProfiles[this_device()])
        if (std::string_view(name) == "res_lines") options::set(name, value);
}

}  // namespace desktop::profiles
