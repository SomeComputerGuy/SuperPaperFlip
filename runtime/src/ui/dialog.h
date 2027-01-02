#pragma once
#include <functional>
#include <string>
#include <vector>

#include "plates.h"

namespace ui {

struct Dialog {
    struct Toggle {
        std::string label;
        bool on;
        std::function<void(bool)> set;
    };
    std::string title, text;
    std::vector<Button> buttons;
    std::function<void(Canvas&, Rect)> art;
    float art_height = 0;
    std::vector<Toggle> toggles;
    int first = -1, cancel = 0;
    bool small = false, within = false;

    int focus() const;
    bool flip(int target);
};

class DialogView : public Targets {
public:
    void open(const Dialog& dialog);
    void draw(Canvas& c, const Dialog& dialog, float d, float seconds, Rect within = {}, float text_scale = 1);
    bool scroll(float lines);
    bool drawn() const { return drawn_; }  // since open()

private:
    struct Words {
        std::string text;
        std::vector<std::u32string> lines;
        const Font* font = nullptr;
        float size = 0, room = -1, line = 0, widest = 0;
        float height() const { return line * (float)lines.size(); }
    };
    void measure(const std::string& text, Face face, float size, float spread);
    void wrap_to(float room);
    void toggle(Canvas& c, const Dialog::Toggle& toggle, Rect to, bool focused, bool down, float text_scale) const;
    void words(Canvas& c, Rect in, float top, bool centre) const;

    Words words_;
    Parchment paper_;
    float wide_ = 0, scroll_ = 0, most_ = 0, d_ = 1;
    float to_ = 0, seconds_ = 0;  // where it scrolls to; when it was drawn last
    bool drawn_ = false;
};

}  // namespace ui
