// SPDX-License-Identifier: MPL-2.0
#include "recording.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace input {
namespace {

constexpr double kTicksPerSecond = 60'750'000;
constexpr struct { const char* name; uint32_t button; } kNames[] = {{"left", kLeft}, {"right", kRight}, {"up", kUp}, {"down", kDown}, {"1", kOne},
                                                                    {"2", kTwo},     {"a", kA},         {"b", kB},   {"plus", kPlus}, {"minus", kMinus}};

bool read_time(const std::string& word, uint64_t before, uint64_t& time) {
    const bool more = word[0] == '+';
    const char* digits = word.c_str() + more;
    char* end = nullptr;
    const double number = strtod(digits, &end);
    const std::string unit = end;
    if (end == digits || !(number >= 0) || number > 1e15) return false;
    if (unit == "ms" || unit == "s") time = (uint64_t)std::llround(number * (unit == "s" ? kTicksPerSecond : kTicksPerSecond / 1000));
    else if (unit.empty()) time = strtoull(digits, nullptr, 10);
    else return false;
    if (more) time += before;
    return time >= before;
}

}  // namespace

bool Recording::read(const std::string& text, std::string& err) {
    lines_.clear(), next_ = 0;
    std::istringstream all(text);
    uint32_t number = 0;
    uint64_t before = 0;
    for (std::string row; std::getline(all, row);) {
        number++;
        row.resize(std::min(row.find('#'), row.size()));
        std::istringstream words(row);
        std::string word;
        if (!(words >> word)) continue;
        Line line{};
        bool good = read_time(word, before, line.time);
        while (good && words >> word) {
            Remote& r = line.remote;
            if (word == "shake") r.shake = true;
            else if (word == "fast") r.fast = true;
            else if (word == "at") r.pointing = good = bool(words >> r.x >> r.y);
            else if (word == "stick") good = bool(words >> r.stick_x >> r.stick_y);
            else if (word == "feels") good = bool(words >> r.acceleration[0] >> r.acceleration[1] >> r.acceleration[2]);
            else {
                good = false;
                for (const auto& n : kNames) if (word == n.name) r.buttons |= n.button, good = true;
            }
        }
        if (!good) return err = "line " + std::to_string(number) + " of the recorded input is wrong: " + row, false;
        lines_.push_back(line);
        before = line.time;
    }
    return true;
}

void Recording::go_to(uint64_t time) {
    for (next_ = 0; next_ < lines_.size() && lines_[next_].time <= time;) next_++;
}

Remote Recording::at(uint64_t time) {
    const size_t before = next_;
    while (next_ < lines_.size() && lines_[next_].time <= time) next_++;
    if (!next_) return {};
    Remote now = lines_[next_ - 1].remote;
    for (size_t i = before; i < next_; i++) now.buttons |= lines_[i].remote.buttons, now.shake |= lines_[i].remote.shake;
    return now;
}

void Recorder::add(uint64_t time, const Remote& remote) {
    if (remote == last_) return;
    last_ = remote;
    fprintf(file_, "%llu", (unsigned long long)time);
    for (const auto& n : kNames) if (remote.buttons & n.button) fprintf(file_, " %s", n.name);
    if (remote.shake) fputs(" shake", file_);
    if (remote.fast) fputs(" fast", file_);
    if (remote.pointing) fprintf(file_, " at %.9g %.9g", remote.x, remote.y);
    if (remote.stick_x != 0 || remote.stick_y != 0) fprintf(file_, " stick %.9g %.9g", remote.stick_x, remote.stick_y);
    const float* a = remote.acceleration;
    if (a[0] != 0 || a[1] != -1 || a[2] != 0) fprintf(file_, " feels %.9g %.9g %.9g", a[0], a[1], a[2]);
    fputc('\n', file_);
    fflush(file_);  // whoever plays may end the program at any moment
}

}  // namespace input
