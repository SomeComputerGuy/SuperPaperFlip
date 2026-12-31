#pragma once
#include <string>
#include <vector>

#include "font.h"

namespace ui {

struct Button {
    enum Look { Normal, Main, Cancel, Close, Red };
    std::string text;
    Look look = Normal;
    const char* picture = nullptr;
};

class Targets {
public:
    int at(float x, float y) const;
    int neighbour(int from, int dx, int dy) const;
    int next(int from, int way) const;

    int focus = -1, pressed = -1;

protected:
    std::vector<Rect> at_;
};

struct ButtonGrid {
    std::vector<Rect> at;
    float scale = 1, height = 0;
};
ButtonGrid button_grid(const std::vector<float>& texts, const std::vector<float>& pads, int most, float room, float tall, float gap);

class Parchment {
public:
    void draw(Canvas& c, Rect to, float d);

private:
    ImagePtr image_;
    float d_ = 0;
};

Color faded(Color c, float a);
void art_button(Canvas& c, const Button& button, Rect to, float size, float d, bool focused, bool down, float dim = 1, Color tint = kWhite);
constexpr Color kPictureDown = 0xFF9A9A9A, kPictureChosen = 0xFFB4B4B4;  // of a button that is a picture
void music_button(Canvas& c, Rect to, bool on, Color tint, const ImagePtr& cross);
void centred(Canvas& c, const std::u32string& t, Face face, Rect in, float cell, Color fill, Color edge, int style = 0);
void green_plate(Canvas& c, Rect to, float d);
void ring(Canvas& c, Rect to, float radius, float wide, Color color);
void selection_mark(Canvas& c, Rect to, float d);
void scroll_bar(Canvas& c, Rect view, float content, float scroll, float unit);

}  // namespace ui
