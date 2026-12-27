// Enlarges a drawing on the graphics chip, with the network realesr-animevideov3 of Real-ESRGAN, run by ncnn.
#pragma once
#include <memory>
#include <span>
#include <string>

#include "pixels.h"

namespace ncnn {
class Net;
}

namespace redraw {

class Enlarger {
public:
    // null: this device has no graphics chip that can do it, or with `error` why it failed this time
    static std::unique_ptr<Enlarger> open(std::string& error);
    static std::string chip();  // the graphics chip and its driver, "" without one
    ~Enlarger();
    bool reads_bc7() const;
    bool reads_astc() const;
    // `colors`: those of `d`, cleaned. The result is kTimes as large; where nothing is drawn it has only their colours. Empty: the chip failed.
    std::vector<Color> run(const std::vector<Color>& colors, const Drawing& d);

private:
    Enlarger();
    std::unique_ptr<ncnn::Net> net_;
};

}  // namespace redraw
