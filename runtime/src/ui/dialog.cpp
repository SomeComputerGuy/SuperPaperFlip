#include "dialog.h"

#include <algorithm>
#include <cmath>

#include "assets.h"
#include "texts.h"

namespace ui {
namespace {

constexpr Color kInk = 0xFF2B2E24, kPlainInk = 0xFF2E3D47, kGreenEdge = 0xFF2F7A22;
constexpr float kSp = 0.85f, kFrame = 52 / 1.5375f, kWidest = 760, kLeast = 420, kSide = 64, kAway = 8, kShare = 0.55f, kSpread = 1.1f, kGlide = 0.06f;
constexpr float kUnderTitle = 14, kOverButtons = 18, kArtButton = 52, kLeastWide = 130, kBox = 468 / 1080.0f;
constexpr float kToggle = 54, kToggleGap = 8, kToggleLeft = 18, kToggleRight = 14, kSwitch = 92, kSwitchTall = 38, kOff = 0.4f;

int primary(const Dialog& q) {
    for (size_t i = 0; i < q.buttons.size(); i++)
        if (q.buttons[i].look == Button::Main) return (int)i;
    return (int)q.buttons.size() - 1;
}

void green_plate(Canvas& c, Rect b, float d) {
    const float s = 10 * d, e = 1.5f * d;
    c.polygon({{b.x + s - e, b.y - e}, {b.right() + 2 * e, b.y - e}, {b.right() - s + e, b.bottom() + e}, {b.x - 2 * e, b.bottom() + e}}, 0xCCFFFFFF);
    const Rect in = b.inset(e, e);
    constexpr int kSteps = 16;
    for (int i = 0; i < kSteps; i++) {
        const float t0 = (float)i / kSteps, t1 = (float)(i + 1) / kSteps;
        Color mix = 0xFF;
        for (int shift = 16; shift >= 0; shift -= 8) mix = mix << 8 | (Color)std::lround((0xB4EA86 >> shift & 255) * (1 - t0) + (0x5DBA42 >> shift & 255) * t0);
        const auto left = [&](float t) { return in.x + s * (1 - t); };
        const auto right = [&](float t) { return in.right() - s * t; };
        const float y0 = in.y + in.h * t0, y1 = in.y + in.h * t1;
        c.polygon({{left(t0), y0}, {right(t0), y0}, {right(t1), y1}, {left(t1), y1}}, mix);
    }
}

void ring(Canvas& c, Rect r, float radius, float wide, Color color) {
    constexpr int kSteps = 8;
    std::vector<std::pair<float, float>> out, in;
    for (int corner = 0; corner < 4; corner++) {
        const float x = corner == 0 || corner == 3 ? r.right() - radius : r.x + radius, y = corner < 2 ? r.bottom() - radius : r.y + radius;
        for (int i = 0; i <= kSteps; i++) {
            const float a = ((float)corner + (float)i / kSteps) * 1.5707963f;
            out.push_back({x + radius * std::cos(a), y + radius * std::sin(a)});
            in.push_back({x + (radius - wide) * std::cos(a), y + (radius - wide) * std::sin(a)});
        }
    }
    for (size_t i = 0, n = out.size(); i < n; i++) c.polygon({out[i], out[(i + 1) % n], in[(i + 1) % n], in[i]}, color);
}

}  // namespace

int Dialog::focus() const {
    if (!toggles.empty()) return (int)buttons.size();
    if (first >= 0 || buttons.empty()) return first;
    const int best = primary(*this);
    if (buttons[best].look != Button::Red) return best;
    for (size_t i = 0; i < buttons.size(); i++)
        if (buttons[i].look != Button::Red) return (int)i;
    return best;
}

bool Dialog::flip(int target) {
    const int i = target - (int)buttons.size();
    if (i < 0 || i >= (int)toggles.size()) return false;
    toggles[i].on = !toggles[i].on;
    toggles[i].set(toggles[i].on);
    return true;
}

void DialogView::open(const Dialog& q) {
    wide_ = scroll_ = to_ = 0;
    pressed = -1;
    focus = q.focus();
    at_.clear();
}

bool DialogView::scroll(float lines) {
    const float was = to_;
    to_ = std::clamp(to_ + lines * words_.line, 0.0f, most_);
    return to_ != was;
}

void DialogView::measure(const std::string& text, Face face, float size, float spread) {
    const std::u32string t = wide(text);
    const Font& f = font(face, t);
    if (words_.text == text && words_.size == size && words_.font == &f) return;
    words_ = {.text = text, .font = &f, .size = size, .line = f.height(size) * spread};
    for (size_t from = 0; from <= t.size();) {
        const size_t end = std::min(t.find(U'\n', from), t.size());
        words_.widest = std::max(words_.widest, f.width(t.substr(from, end - from), size));
        from = end + 1;
    }
}

void DialogView::wrap_to(float room) {
    if (words_.room == room || !words_.font) return;
    words_.room = room;
    words_.lines = words_.text.empty() ? std::vector<std::u32string>() : wrap(*words_.font, wide(words_.text), words_.size, room);
}

void DialogView::words(Canvas& c, Rect in, float top, bool centre) const {
    const Font& f = *words_.font;
    for (size_t i = std::max(0.0f, (in.y - top) / words_.line); i < words_.lines.size(); i++) {
        const float y = top + (float)i * words_.line;
        if (y > in.bottom()) break;
        const std::u32string& s = words_.lines[i];
        const float x = in.x + (centre ? (in.w - f.width(s, words_.size)) / 2 : 0);
        f.draw(c, s, x, y + (words_.line - f.height(words_.size)) / 2, words_.size, centre ? kInk : kPlainInk, centre ? kInk : kPlainInk, 0);
    }
}

void DialogView::toggle(Canvas& c, const Dialog::Toggle& t, Rect to, bool focused, bool down) const {
    constexpr Color kGlow = 0xFFFFF4AE, kEdge = 0xFFF2D21C;
    c.round(to, 14 * d_, focused ? kGlow : 0x1F000000);
    if (focused) ring(c, to, 14 * d_, 3 * d_, kEdge);
    const Rect button{to.right() - (kToggleRight + kSwitch) * d_, to.cy() - kSwitchTall / 2 * d_, kSwitch * d_, kSwitchTall * d_};
    const std::u32string label = wide(t.label);
    const Font& f = font(kGame, label);
    const float x = to.x + kToggleLeft * d_, room = button.x - x - 6 * d_, size = std::min(17 * kSp * d_, 17 * kSp * d_ * room / std::max(1.0f, f.width(label, 17 * kSp * d_)));
    f.draw(c, label, x, to.cy() - f.height(size) / 2, size, kPlainInk, kPlainInk, 0);
    const Button b{ui::text(t.on ? "opt_on" : "opt_off")};
    art_button(c, b, button, 15 * kSp * d_, d_, focused, down);
}

void DialogView::draw(Canvas& c, const Dialog& q, float d, float seconds, Rect within) {
    d_ = d;
    const bool boxed = q.within && within.w > 0, bare = q.text.empty() && !q.art && q.toggles.empty();
    const float sp = d * kSp;
    const NinePatch box = nine_patch("setup_box.9.png");
    float left = (kFrame + 20) * d, right = left, top = (kFrame + 12) * d, bottom = (kFrame + 14) * d;
    if (boxed && box.image) {
        const float k = kBox * d;
        left = box.content.x * k + 6 * d;
        right = (box.image->w - box.content.right()) * k + 6 * d;
        top = box.content.y * k + 2 * d;
        bottom = (box.image->h - box.content.bottom()) * k + 4 * d;
    }
    const float most = boxed ? within.w : std::min(c.width() - kSide * d, kWidest * d), room = most - left - right, bar = 12 * d;
    measure(q.text, q.small ? kPlain : kGame, (q.small ? 13 : 17) * sp, kSpread);

    const std::u32string title = wide(q.title);
    const Font& head = font(kGame, title);
    const float title_cell = head.height(22 * sp);
    const float title_text = title.empty() ? 0 : head.width(title, title_cell / head.height(1));
    const float title_wide = title.empty() ? 0 : std::min(title_text + 50 * d, room);
    const float title_tall = title.empty() ? 0 : title_cell + 18 * d;

    const int n = (int)q.buttons.size();
    const float tall = kArtButton * d;
    std::vector<float> texts(n), pads(n);
    for (int i = 0; i < n; i++) {
        const Button& b = q.buttons[i];
        const ImagePtr p = b.picture ? picture(b.picture) : nullptr;
        const std::u32string t = wide(b.text);
        texts[i] = p ? 0 : font(kGame, t).width(t, 17 * sp) + 2;
        pads[i] = p ? tall * (float)p->w / (float)p->h : tall * 0.6f;
    }
    ButtonGrid grid;
    const float gap = 12 * d, over_buttons = n ? kOverButtons * d : 0;
    float buttons_wide = 0;
    std::vector<float> natural(n);
    for (int i = 0; i < n; i++) natural[i] = texts[i] > 0 ? std::max(kLeastWide * d, texts[i] + pads[i]) : pads[i];
    if (n) {
        float all = gap * (float)(n - 1);
        for (float w : natural) all += w;
        const int per = all <= room ? n : std::min(n, 2);
        grid = button_grid(texts, pads, per, std::min(all, room), tall, gap);
        if (all <= room) {
            float x = 0;
            for (int i = 0; i < n; i++) {
                grid.at[i] = {x, 0, natural[i], tall};
                x += natural[i] + gap;
            }
            grid.scale = 1;
        }
        buttons_wide = std::min(all, room);
    }

    const int m = (int)q.toggles.size();
    const bool all_off = m && std::none_of(q.toggles.begin(), q.toggles.end(), [](const Dialog::Toggle& t) { return t.on; });
    float toggles_wide = 0;
    for (const Dialog::Toggle& t : q.toggles) {
        const std::u32string label = wide(t.label);
        toggles_wide = std::max(toggles_wide, font(kGame, label).width(label, 17 * sp) + (kToggleLeft + 6 + kSwitch + kToggleRight) * d);
    }
    const float extra = q.art ? q.art_height * d + (q.text.empty() ? 0 : 8 * d) : 0;
    const float want = std::max({words_.widest + 1, title_wide, buttons_wide, toggles_wide});
    float width = boxed ? most : bare ? std::min(most, want + left + right) : std::clamp(want + left + right, std::min(most, kLeast * d), most);
    if (!q.art && !boxed) {
        wide_ = std::max(wide_, width / d);
        width = std::min(wide_ * d, most);
    }
    const float full = boxed ? within.h : c.height() - 2 * kAway * d, cap = c.height() * kShare;
    float inner = width - left - right;
    wrap_to(inner);
    bool beside = !q.title.empty() && !q.text.empty() && !extra && !m && room - title_wide - 20 * d > 0;
    if (beside) {
        wrap_to(room - title_wide - 20 * d);
        beside = words_.lines.size() <= 2;
        if (!beside) wrap_to(inner);
        else if (!boxed) width = std::clamp(title_wide + 20 * d + words_.widest + 1 + left + right, std::min(most, kLeast * d), most);
    }

    const float head_tall = title.empty() ? 0 : beside ? std::max(title_tall, words_.height()) : title_tall + kUnderTitle * d;
    const auto fixed = [&] { return top + bottom + head_tall + (float)m * (kToggle + kToggleGap) * d + over_buttons + grid.height; };
    const auto body = [&] { return beside ? 0 : words_.height() + extra; };
    const auto seen = [&] { return std::max(0.0f, std::min({body(), cap, full - fixed()})); };

    float shown = seen();
    const bool scrolls = shown < body() - 0.5f;
    if (scrolls) {
        wrap_to(inner - bar);
        shown = seen();
    }
    most_ = std::max(0.0f, body() - shown);
    to_ = std::clamp(to_, 0.0f, most_);
    scroll_ = std::clamp(to_ - (to_ - scroll_) * std::exp(-std::max(0.0f, seconds - seconds_) / kGlide), 0.0f, most_);
    seconds_ = seconds;
    const float height = fixed() + shown;

    const float x0 = boxed ? within.x : (c.width() - width) / 2;
    const float y0 = boxed ? within.y + (within.h - height) / 2 : (c.height() - height) / 2;
    const Rect card{x0, y0, width, height};
    if (boxed) c.nine(box, card, kBox * d);
    else paper_.draw(c, card, d);
    const Rect in{card.x + left, card.y + top, width - left - right, height - top - bottom};
    float y = in.y;
    if (!title.empty()) {
        const Rect plate{bare ? in.cx() - title_wide / 2 : in.x, y + (beside ? (head_tall - title_tall) / 2 : 0), title_wide, title_tall};
        green_plate(c, {plate.x, plate.y, plate.w, plate.h - 4 * d}, d);
        centred(c, title, kGame, {plate.x + 24 * d, plate.y, plate.w - 50 * d, plate.h - 4 * d}, title_cell, kWhite, kGreenEdge);
        if (beside) words(c, {plate.right() + 20 * d, y, in.right() - plate.right() - 20 * d, head_tall}, y + (head_tall - words_.height()) / 2, false);
        y += head_tall;
    }
    if (!beside && shown > 0) {
        const Rect view{in.x, y, in.w, shown};
        const Rect text_in{view.x, view.y, view.w - (scrolls ? bar : 0), view.h};
        const float from = view.y - scroll_;
        c.push_clip(view);
        words(c, text_in, from, false);
        if (q.art) q.art(c, {text_in.x, from + words_.height() + (q.text.empty() ? 0 : 8 * d), text_in.w, q.art_height * d});
        c.pop_clip();
        if (scrolls) scroll_bar(c, view, body(), scroll_, d);
    }
    y += shown;
    at_.assign(n + m, {});
    for (int i = 0; i < m; i++) {
        at_[n + i] = {in.x, y + kToggleGap * d, in.w, kToggle * d};
        toggle(c, q.toggles[i], at_[n + i], n + i == focus, n + i == focus && n + i == pressed);
        y += (kToggle + kToggleGap) * d;
    }
    y += over_buttons;
    for (int i = 0; i < n; i++) {
        const Button& b = q.buttons[i];
        const bool chosen = i == focus, down = chosen && i == pressed;
        Rect at = grid.at[i];
        at.x += bare ? in.cx() - buttons_wide / 2 : in.right() - buttons_wide;
        at.y += y;
        const bool off = all_off && i == n - 1;
        if (!off) at_[i] = at;
        Button plain = b;
        if (i == primary(q) && b.look != Button::Red) plain.look = Button::Main;
        art_button(c, plain, at, 17 * sp * grid.scale, d, chosen, down, off ? kOff : 1);
    }
}

}  // namespace ui
