// Enlarges a drawing with the network realesr-animevideov3 of Real-ESRGAN, run by ncnn: on the graphics chip, or on the processor where that one can't.
#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>

#include "pixels.h"

namespace ncnn {
class Net;
}

#ifdef __ANDROID__
extern "C" void* (*superpaperflip_vulkan)();  // opens another Vulkan library than the system's; set before anything here is used, nullptr: the system's (cmake/patch_ncnn.cmake)
#endif

namespace redraw {

class Enlarger {
public:
    static std::unique_ptr<Enlarger> open();  // null: there is no graphics chip, not even to show the results
    // Whether the graphics chip does it, and does it right; with `error` why it failed this time. Without this, or if it says no, only the processor is used.
    bool use_chip(std::string& error, bool matrices, const std::function<void()>& begins, const std::function<bool()>& cancel);
    static bool powervr();
    bool by_chip() const { return chip_ != nullptr; }
    void leave_chip();
    static std::string chip();  // the graphics chip and its driver, "" without one; to be asked before there is an Enlarger
    ~Enlarger();
    bool reads_bc7() const;
    bool reads_astc() const;
    // `colors`: those of `d`, cleaned. The result is kTimes as large; where nothing is drawn it has only their colours. Empty: the chip failed.
    std::vector<Color> run(const std::vector<Color>& colors, const Drawing& d) const;
    // The same on the processor, for any number of threads at once. Empty: too little memory, or `stop` said so.
    std::vector<Color> run_by_processor(const std::vector<Color>& colors, const Drawing& d, const std::function<bool()>& stop);

private:
    Enlarger();
    std::unique_ptr<ncnn::Net> chip_, processor_;
    std::once_flag loaded_;
};

}  // namespace redraw
