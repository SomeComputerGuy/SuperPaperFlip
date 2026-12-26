#pragma once
#include <string>
#include <vector>

#include "plates.h"

namespace ui {

struct SetupPage {
    std::string words, status, detail, info, music;  // music: the text of its button; "": none
    std::vector<Button> buttons;
    float done = -1;
    bool problem = false, stopping = false;

    bool empty() const { return words.empty() && status.empty() && buttons.empty(); }
};

class SetupView : public Targets {
public:
    void draw(Canvas& canvas, const SetupPage& page);
    bool is_info(int target) const { return info_ && target + 1 == (int)at_.size(); }
    bool is_music(int target) const { return music_ && target + 1 + info_ == (int)at_.size(); }
    Rect dialog_box() const { return box_; }

private:
    void banner(Canvas& c, const SetupPage& page, float d);
    void banner_card(Canvas& c, const SetupPage& page, Rect area, float d);
    void corner(Canvas& c, Rect to);

    bool info_ = false, music_ = false;
    Rect box_;
};

}  // namespace ui
