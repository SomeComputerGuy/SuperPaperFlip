// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "../hud/page.h"
#include "../ui/canvas.h"

namespace desktop {

class PiecePainter {
public:
    using Text = std::function<std::string(const hud::Piece& piece)>;
    void paint(ui::Canvas& canvas, const std::vector<hud::Piece>& pieces, const Text& text, float alpha);

private:
    std::unordered_map<uint64_t, ui::ImagePtr> images_;
};

std::string word(hud::Word word);

}  // namespace desktop
