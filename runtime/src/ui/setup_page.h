#pragma once
#include <string>
#include <unordered_map>
#include <vector>

#include "../art/scene.h"
#include "plates.h"

namespace ui {

struct SetupPage {
    enum Music { None, Off, On };
    std::string words, status, detail, info;
    Music music = None;  // its button
    std::vector<Button> buttons;
    float done = -1;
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

private:
    void banner(Canvas& c, const SetupPage& page, float d, float seconds);
    void banner_card(Canvas& c, const SetupPage& page, Rect area, float d, float seconds);
    void corner(Canvas& c, Rect to, ImagePtr image);
    ImagePtr scene_image(const art::Picture& p);
    void draw_scene(Canvas& c, float card_wide, float card_tall, float seconds);
    void sprites(Canvas& c);

    bool info_ = false, music_ = false;
    Rect box_, left_, right_;  // where a dialog fits; the buttons in the corners
    std::unique_ptr<art::Scene> scene_;
    std::vector<art::Sprite> sprites_;
    std::vector<art::Corner> corners_;
    std::vector<Vertex> mesh_;
    std::unordered_map<int, ImagePtr> images_;  // of the scene, by their numbers
    float tall_ = 0, wide_ = 0, high_ = 0;  // the card of the last picture, and the page
    float level_ = -1, level_at_ = 0;  // the bar as it is drawn, and when
};

}  // namespace ui
