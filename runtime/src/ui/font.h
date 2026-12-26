#pragma once
#include <memory>
#include <string>
#include <vector>

#include "canvas.h"

namespace ui {

std::u32string wide(const std::string& utf8);

enum Face { kPlain, kGame };  // kGame: the game's lettering (art/lettering.h) once it is there, for texts that it has all letters for
enum FontStyle { kShadow = 1, kBold = 2 };

class Font {
public:
    virtual ~Font() = default;
    virtual bool covers(const std::u32string& s) const = 0;
    virtual float width(const std::u32string& s, float size) const = 0;
    virtual float height(float size) const = 0;
    virtual void draw(Canvas& canvas, const std::u32string& s, float x, float y, float size, Color fill, Color edge, int style) const = 0;
};

void use_game_font(std::string file);  // the file's contents
bool use_system_font(const std::string& file, int index, const std::u32string& needed);

const Font& font(Face face, const std::u32string& text);
std::vector<std::u32string> wrap(const Font& font, const std::u32string& text, float size, float room);

}  // namespace ui
