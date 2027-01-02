// SPDX-License-Identifier: MPL-2.0
#include "piece_painter.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

#include "../ui/font.h"
#include "../ui/texts.h"

namespace desktop {
namespace {

using hud::Piece;

constexpr const char* kWords[] = {"hp", "score", "coins", "pixls", "items", "game_menu", "settings", "tap_again", "close", "what_next", "people", "shops", "things", "save", "places", "cards", "shown", "hidden", "room_map", "level_map", "guide",
                                  "key_here", "key_letter", "key_story", "key_pale", "key_lands", "key_half", "key_things", "key_places", "key_cards", "key_counts",
                                  "hand_move", "hand_zoom", "hand_map", "hand_mario", "hand_letter", "hand_row", "hand_back", "hand_guide",
                                  "mark_chest", "mark_item", "mark_card", "mark_treasure", "mark_save", "mark_heal", "mark_shop", "mark_inn", "mark_fortune", "mark_card_shop", "mark_cook", "mark_bar", "mark_person", "mark_lock", "mark_star", "mark_pillar", "mark_boss", "mark_joins", "mark_task", "mark_secret", "mark_chapter", "mark_way", "mark_use"};
static_assert(std::size(kWords) == (size_t)hud::Word::kWords);
constexpr ui::Color kCountEdge = 0x2A2018;
constexpr float kSmallest = 0.62f, kLine = 1.17f, kLabelEdge = 0.4f, kLabelRim = 0.06f;
constexpr int kArc = 8;

ui::Color with(uint32_t colour, float alpha) { return (colour & 0xFFFFFF) | (ui::Color)std::lround(255 * std::clamp(alpha, 0.0f, 1.0f)) << 24; }

void line(ui::Canvas& canvas, const std::u32string& s, const ui::Font& font, const ui::Rect& in, float size, int align, ui::Color colour) {
    const float wide = font.width(s, size);
    font.draw(canvas, s, align < 0 ? in.x : align > 0 ? in.right() - wide : in.cx() - wide / 2, in.cy() - font.height(size) / 2, size, colour, colour);
}

void one_line(ui::Canvas& canvas, const std::string& text, const ui::Rect& in, float size, int align, ui::Color colour) {
    const std::u32string s = ui::wide(text);
    const ui::Font& font = ui::font(ui::kGame, s);
    line(canvas, s, font, in, size * std::min(1.0f, in.w / std::max(1.0f, font.width(s, size))), align, colour);
}

void paragraph(ui::Canvas& canvas, const std::string& text, const ui::Rect& in, float size, int align, ui::Color colour) {
    const std::u32string s = ui::wide(text);
    const ui::Font& font = ui::font(ui::kGame, s);
    float widest = 1;
    for (size_t from = 0; from < s.size();) {
        const size_t to = std::min(s.find_first_of(U" \n", from), s.size());
        const std::u32string one = s.substr(from, to - from);
        if (std::ranges::none_of(one, [](char32_t c) { return c >= 0x2E80; })) widest = std::max(widest, font.width(one, size));
        from = to + 1;
    }
    size *= std::max(std::min((in.w - 1) / widest, 1.0f), kSmallest);
    std::vector<std::u32string> lines;
    for (;; size *= 0.95f) {
        lines = ui::wrap(font, s, size, in.w);
        if ((float)lines.size() * kLine * size <= in.h || size < 8) break;
    }
    const float top = in.cy() - (float)lines.size() * kLine * size / 2;
    for (size_t i = 0; i < lines.size(); i++) line(canvas, lines[i], font, {in.x, top + (float)i * kLine * size, in.w, kLine * size}, size, align, colour);
}

void label(ui::Canvas& canvas, const std::string& text, const ui::Rect& in, float size, float middle, ui::Color colour, ui::Color letters) {
    const std::u32string s = ui::wide(text);
    const ui::Font& font = ui::font(ui::kGame, s);
    const float edge = in.h * kLabelEdge, wide = std::min(in.w, font.width(s, size) + 2 * edge);
    const ui::Rect at{in.x + std::clamp(middle - wide / 2 - in.x, 0.0f, std::max(0.0f, in.w - wide)), in.y, wide, in.h}, rim{at.x - in.h * kLabelRim, at.y - in.h * kLabelRim, at.w + 2 * in.h * kLabelRim, at.h + 2 * in.h * kLabelRim};
    canvas.round(rim, rim.h / 3, letters), canvas.round(at, at.h / 3, colour);
    one_line(canvas, text, {at.x + edge, at.y, at.w - 2 * edge, at.h}, size, 0, letters);
}

void count(ui::Canvas& canvas, int many, const ui::Rect& in, float alpha) {
    const std::u32string s = ui::wide(std::to_string(many));
    const ui::Font& font = ui::font(ui::kGame, s);
    const float size = in.h * 0.63f;
    font.draw(canvas, s, in.right() - font.width(s, size) / 2, in.bottom() - size * 0.24f - font.height(size) / 2, size, with(0xFFFFFF, alpha), with(kCountEdge, alpha));
}

void round_off(ui::Canvas& canvas, const ui::Rect& r, float radius, ui::Color colour) {
    for (int corner = 0; corner < 4; corner++) {
        const float x = corner & 1 ? r.right() : r.x, y = corner & 2 ? r.bottom() : r.y, in_x = corner & 1 ? -radius : radius, in_y = corner & 2 ? -radius : radius;
        std::vector<std::pair<float, float>> points = {{x, y}};
        for (int i = 0; i <= kArc; i++) {
            const float angle = std::numbers::pi_v<float> / 2 * (float)i / kArc;
            points.emplace_back(x + in_x * (1 - std::cos(angle)), y + in_y * (1 - std::sin(angle)));
        }
        canvas.polygon(points, colour);
    }
}

}  // namespace

std::string word(hud::Word word) { return ui::text((std::string("page_") + kWords[(size_t)word]).c_str()); }

void PiecePainter::paint(ui::Canvas& canvas, const std::vector<Piece>& pieces, const Text& text, float alpha) {
    std::erase_if(images_, [&](const auto& i) { return std::ranges::none_of(pieces, [&](const Piece& p) { return p.image && p.image->id == i.first; }); });
    const Piece* field = nullptr;
    for (const Piece& p : pieces) {
        const ui::Rect at{p.x, p.y, p.w, p.h};
        const float a = p.alpha * alpha;
        const ui::Color colour = with(p.colour, a);
        switch (p.kind) {
            case Piece::Picture: {
                if (!p.image) break;
                ui::ImagePtr& image = images_[p.image->id];
                if (!image) image = std::make_shared<ui::Image>(p.image->w, p.image->h, p.image->pixels);
                canvas.image(image, at, with(0xFFFFFF, a));
                if (p.count > 1) count(canvas, p.count, at, a);
                break;
            }
            case Piece::Plate: p.size > 0 ? canvas.round(at, p.size, colour) : canvas.fill(at, colour); break;
            case Piece::Text: one_line(canvas, text(p), at, p.size, p.align, colour); break;
            case Piece::Words: p.count > 1 ? paragraph(canvas, text(p), at, p.size, p.align, colour) : one_line(canvas, text(p), at, p.size, p.align, colour); break;
            case Piece::Paragraph: paragraph(canvas, text(p), at, p.size, p.align, colour); break;
            case Piece::Label: case Piece::NamedLabel: label(canvas, text(p), at, p.size, (float)p.count, colour, with(kCountEdge, a)); break;
            case Piece::Field:
                field = &p;
                canvas.push_clip(at);
                canvas.fill(at, colour);
                break;
            case Piece::End:
                canvas.pop_clip();
                if (field) round_off(canvas, {field->x, field->y, field->w, field->h}, field->size, with(0, alpha));
                field = nullptr;
                break;
        }
    }
}

}  // namespace desktop
