#pragma once
#include <string>
#include <vector>

#include "../art/scene.h"
#include "plates.h"
#include "sprites.h"

namespace ui {

struct SetupPage {
    struct Line {
        std::string text, place;
        bool folder = false;
    };
    enum Music { None, Off, On };
    std::string words, status, detail, info;
    Music music = None;  // its button
    std::vector<Button> buttons;
    std::vector<Line> lines;  // a list to choose from, fills the page; its targets come after the buttons
    float done = -1;
    int back = -1, line = 0;  // back: the button that Back presses. line: the one chosen at first
    bool list = false;
    bool problem = false, stopping = false;

    bool empty() const { return words.empty() && status.empty() && buttons.empty(); }
};

class SetupView : public Targets {
public:
    // `seconds`: since the pages began; everything that moves follows from it
    void draw(Canvas& canvas, const SetupPage& page, float seconds);
    // the opened game's own pictures, once they are ready, in place of our banner; nullptr: our banner
    void set_scene(std::unique_ptr<art::Scene> scene);
    bool is_info(int target) const { return info_ && target + 1 == (int)at_.size(); }
    bool is_music(int target) const { return music_ && target + 1 + info_ == (int)at_.size(); }
    Rect dialog_box() const { return box_; }
    // whether the target can be seen there: a line of the list can be scrolled out of it
    bool shows(float x, float y, int target) const { return target < (int)buttons_ || is_info(target) || is_music(target) || view_.w <= 0 || view_.contains(x, y); }
    void reveal() { reveal_ = true; }
    void scroll(float lines) { scroll_ += lines * row_; }
    void drag(float pixels) { scroll_ += pixels; }
    void top() { scroll_ = 0; }

private:
    void banner(Canvas& c, const SetupPage& page, float d, float seconds);
    float background(Canvas& c, float d);  // where the title in the picture ends
    void list(Canvas& c, const SetupPage& page, float d);
    void banner_card(Canvas& c, const SetupPage& page, Rect area, float d, float seconds);
    Color corner(Rect to);
    void draw_scene(Canvas& c, float card_wide, float card_tall, float seconds);

    bool info_ = false, music_ = false;
    size_t buttons_ = 0;
    Rect view_;  // of the list
    bool reveal_ = false;
    float scroll_ = 0, row_ = 0;
    Rect box_, left_, right_;  // where a dialog fits; the buttons in the corners
    std::unique_ptr<art::Scene> scene_;
    Sprites sprites_;  // of the scene
    float tall_ = 0, wide_ = 0, high_ = 0;  // the card of the last picture, and the page
    float level_ = -1, level_at_ = 0;  // the bar as it is drawn, and when
};

}  // namespace ui
