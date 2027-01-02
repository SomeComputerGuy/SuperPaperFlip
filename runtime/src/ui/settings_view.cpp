#include "settings_view.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <tuple>
#include <utility>

#include "assets.h"

namespace ui {
namespace {

constexpr Color kInk = 0xFF2E3D47, kHintInk = 0xFF51626E, kGreenEdge = 0xFF2F7A22, kGlow = 0xFFFFF4AE, kOnArt = 0xFF0B1A0B, kDim = 0x99203448, kPage = 0xFF069E9A;
constexpr float kTitleSize = 22, kHintSize = 17, kHeadSize = 22, kHeadBig = 24, kRowGap = 8, kSectionGap = 16, kIndent = 28, kLine = 1.19f, kOff = 0.7f, kDisabled = 0.4f;
constexpr float kLeastRow = 58, kValue = 48, kLeastValue = 150, kWidestValue = 300, kValueText = 0.42f, kValuePad = 0.4f, kArrow = 0.55f, kOpen = 1.6f, kRest = 0.94f;
constexpr float kBandLeft = 28, kBandRight = 30, kPictureWide = 112, kPictureTall = 63;
constexpr float kChosenText = 1.12f, kChosenPlate = 1.08f, kChosenHeight = 1.2f, kSlide = 0.8f, kPageStep = 0.7f;
constexpr float kSide = 64, kEdge = 12, kHalf = 360, kTabTop = 8, kTab = 92, kFootGap = 10, kGap = 0.12f, kTabText = 0.46f, kBox = 468 / 1080.0f;
constexpr float kCloser = 1.02f, kSwayX = 23, kSwayY = 17;  // the background is so much larger than the window, which it drifts through in so many seconds
constexpr uint32_t kCard = 0xF2FFFFFF;
constexpr Color kDotColour = 0xFFD9480F;
constexpr float kDot = 9;
constexpr int kSliderStep = 5;
constexpr float kPi = 3.14159265f;

Rect scaled(Rect r, float by) { return r.inset(r.w * (1 - by) / 2, r.h * (1 - by) / 2); }

}  // namespace

void SettingsView::set_background(ImagePtr picture, std::unique_ptr<art::Scene> scene) {
    background_ = std::move(picture);
    if (scene_) scene_->leave();
    scene_ = std::move(scene);
    sprites_ = {};
}

void SettingsView::start(int tab) {
    turn_++;
    pages_.clear();
    asking_ = held_ = sliding_ = false;
    corner_ = Corner::None;
    tab_ = std::clamp(tab, 0, (int)tabs.size() - 1);
    zone_ = kTabs;
    row_ = -1;
    scroll_ = 0;
    slide_from_ = -10;
    refill();
}

bool SettingsView::can(int i) const {
    if (i < 0 || i >= (int)rows_.size()) return false;
    const Row& r = rows_[i];
    return r.enabled && r.kind != Row::Heading && r.kind != Row::Note && (r.kind != Row::Slot || r.first || r.second);
}

void SettingsView::refill() {
    const bool chosen = row_ >= 0 && row_ < (int)rows_.size();
    const std::string label = chosen ? rows_[row_].label : "";
    if (!chosen) anchor_ = -1;
    else if (heights_.size() == rows_.size()) anchor_top_ = top_of(row_);
    rows_ = pages_.empty() ? tabs[tab_].rows() : pages_.back().rows();
    heights_.clear();
    if (chosen) {
        int like = -1;
        for (int i = 0; i < (int)rows_.size(); i++)
            if (can(i) && rows_[i].label == label && (like < 0 || std::abs(i - row_) < std::abs(like - row_))) like = i;
        if (like >= 0) row_ = like;
        anchor_ = row_;
    }
    if (row_ >= (int)rows_.size()) row_ = (int)rows_.size() - 1;
    while (row_ >= 0 && !can(row_)) row_--;
    for (int i = 0; chosen && row_ < 0 && i < (int)rows_.size(); i++)
        if (can(i)) row_ = i;
    settle();
}

void SettingsView::settle() {
    if (row_ >= 0 && row_ < (int)rows_.size() && rows_[row_].kind == Row::Slot && !(sub_ ? rows_[row_].second : rows_[row_].first)) sub_ = !sub_;
}

void SettingsView::open(Rows page) {
    turn_++;
    pages_.push_back({std::move(page), row_, scroll_});
    scroll_ = 0;
    sub_ = 0;
    row_ = -1;
    refill();
    zone_ = kRows;
    for (row_ = 0; row_ < (int)rows_.size() && (!can(row_) || rows_[row_].kind == Row::Title || rows_[row_].kind == Row::Delete); row_++) {}
    if (row_ == (int)rows_.size())
        for (row_ = 0; row_ < (int)rows_.size() && !can(row_); row_++) {}
    if (row_ == (int)rows_.size()) row_ = 0;
    settle();
}

void SettingsView::play(Sound sound) {
    played_ = true;
    if (on_sound) on_sound(sound);
}

void SettingsView::answer(int button) {
    if (question_.flip(button)) return play(Sound::Decide);
    play(button == question_.cancel ? Sound::Cancel : Sound::Decide);
    dismiss();
    if (const auto act = std::exchange(answer_, nullptr)) act(button);
}

void SettingsView::quit_asked() {
    play(Sound::Decide);
    on_quit();
}

void SettingsView::corner_asked(Corner corner) {
    play(Sound::Decide);
    corner == Corner::Info ? on_info() : on_music();
}

// round in a circle: the music, the tabs, the information
void SettingsView::step_tabs(int way) {
    const int n = (int)tabs.size(), first = on_music ? -1 : 0, count = n + 1 - first;
    const int at = corner_ == Corner::Music ? -1 : corner_ == Corner::Info ? n : tab_, to = first + (at - first + way + count) % count;
    if (to >= 0 && to < n) return choose_tab(to);
    corner_ = to < 0 ? Corner::Music : Corner::Info;
}

void SettingsView::go_back() {
    played_ = true;
    if (pages_.empty()) {
        if (on_close) on_close();
        return;
    }
    play(Sound::Cancel);
    leave_page();
    refill();
}

void SettingsView::back_to(size_t depth) {
    if (pages_.size() <= depth) return;
    while (pages_.size() > depth) leave_page();
    refill();
}

void SettingsView::leave_page() {
    turn_++;
    const Page last = pages_.back();
    pages_.pop_back();
    row_ = last.focus;
    scroll_ = last.scroll;
    zone_ = kRows;
    rows_.clear();
}

void SettingsView::choose_tab(int t) {
    const int n = (int)tabs.size();
    t = (t + n) % n;
    corner_ = Corner::None;
    if (t == tab_ && pages_.empty()) return;
    turn_++;
    play(Sound::Tab);
    slide_way_ = t > tab_ ? 1 : t < tab_ ? -1 : 0;
    slide_from_ = seconds_;
    pages_.clear();
    tab_ = t;
    zone_ = kTabs;
    row_ = -1;
    scroll_ = 0;
    if (scene_ && slide_way_) scene_->change_menu();
    refill();
}

void SettingsView::ask(Dialog question, std::function<void(int)> answer) {
    question_ = std::move(question);
    answer_ = std::move(answer);
    asking_ = true;
    held_ = dragged_ = sliding_ = false;
    turn_++;
    dialog_.open(question_);
}

void SettingsView::say(Dialog message) {
    if (!asking_) return;
    if (message.buttons.size() != question_.buttons.size()) dialog_.open(message);
    question_ = std::move(message);
}

void SettingsView::press(const Row& pressed, int sub, int way) {
    const Row r = pressed;
    if (!r.enabled) return;
    const int n = (int)r.values.size();
    switch (r.kind) {
    case Row::Title: return go_back();
    case Row::Toggle:
        play(Sound::Decide);
        r.act(!r.at);
        break;
    case Row::Choice: {
        const int to = r.wrap ? (r.at + way + n) % n : std::clamp(r.at + way, 0, n - 1);
        if (to == r.at) return;
        play(Sound::Decide);
        r.act(to);
        break;
    }
    case Row::Slot:
        if (!(sub ? r.second : r.first)) return;
        play(Sound::Decide);
        r.act(sub);
        break;
    case Row::Open:
    case Row::Delete:
        play(Sound::Decide);
        return r.act(0);
    default: return;
    }
    refill();
}

void SettingsView::slide(int to) {
    const Row r = rows_[row_];
    to = std::clamp(to, 0, 100);
    if (to == r.at) return;
    r.act(to);
    play(Sound::Cursor);
    refill();
}

void SettingsView::slide_to(float x) {
    const Rect& b = places_[row_].button;
    slide((int)std::lround((x - b.x) / b.w * 100 / kSliderStep) * kSliderStep);
}

float SettingsView::top_of(int row) const {
    float y = px(4);
    for (int i = 0; i <= row && i < (int)heights_.size(); i++) {
        if (i && rows_[i].kind == Row::Heading) y += px(kSectionGap);
        if (i < row) y += heights_[i] + px(kRowGap);
    }
    return y;
}

void SettingsView::move(int way) {
    if (zone_ == kRows && heights_.size() == rows_.size() && !rows_.empty()) {
        int to = row_ + way;
        while (to >= 0 && to < (int)rows_.size() && !can(to)) to += way;
        const bool last = to >= (int)rows_.size();
        const float end = scroll_ + view_.h;
        if (way > 0 ? (last ? content_ - 1 : top_of(to) + heights_[to] - view_.h) > end : scroll_ > 0 && (to < 0 || top_of(to) + view_.h < scroll_)) {
            scroll_ += way * view_.h * kPageStep;
            return;
        }
    }
    corner_ = Corner::None;
    if (zone_ == kTabs) {
        if (way > 0) {
            for (int i = 0; i < (int)rows_.size(); i++)
                if (can(i)) {
                    zone_ = kRows;
                    row_ = i;
                    break;
                }
            if (zone_ == kTabs) zone_ = kFoot;
        }
    } else if (zone_ == kFoot) {
        if (way < 0) {
            zone_ = kTabs;
            for (int i = (int)rows_.size() - 1; i >= 0; i--)
                if (can(i)) {
                    zone_ = kRows;
                    row_ = i;
                    break;
                }
        }
    } else {
        int to = row_ + way;
        while (to >= 0 && to < (int)rows_.size() && !can(to)) to += way;
        if (to < 0) zone_ = kTabs;
        else if (to >= (int)rows_.size()) zone_ = kFoot, foot_ = 1;
        else row_ = to;
    }
    if (zone_ == kRows) settle();
    reveal_ = true;
}

void SettingsView::input(Input key) {
    const auto place = [&] { return std::tuple(zone_, zone_ == kFoot ? foot_ : zone_ == kRows ? row_ : 0, sub_, corner_, asking_, asking_ ? dialog_.focus : 0); };
    const auto was = place();
    played_ = false;
    handle(key);
    if (!played_ && place() != was) play(Sound::Cursor);
}

void SettingsView::handle(Input key) {
    if (unseen()) return;
    if (asking_) {
        const auto go = [&](int dx, int dy) {
            const int was = std::exchange(dialog_.focus, dialog_.neighbour(dialog_.focus, dx, dy));
            if (dialog_.focus == was && dy) dialog_.scroll(3 * (float)dy);
        };
        if (key == Input::Left) go(-1, 0);
        else if (key == Input::Right) go(1, 0);
        else if (key == Input::Up) go(0, -1);
        else if (key == Input::Down) go(0, 1);
        else if (question_.buttons.empty()) return;
        else if (key == Input::Ok ? dialog_.focus >= 0 : key == Input::Back) answer(key == Input::Ok ? dialog_.focus : question_.cancel);
        return;
    }
    switch (key) {
    case Input::Up: return move(-1);
    case Input::Down: return move(1);
    case Input::Back: return go_back();
    case Input::PreviousTab: return choose_tab(tab_ - 1);
    case Input::NextTab: return choose_tab(tab_ + 1);
    case Input::Left:
    case Input::Right: {
        const int way = key == Input::Right ? 1 : -1;
        if (zone_ == kTabs) {
            return step_tabs(way);
        }
        if (zone_ == kFoot) {
            foot_ = way > 0;
            return;
        }
        if (row_ < 0 || row_ >= (int)rows_.size()) return;
        const Row& r = rows_[row_];
        if (r.kind == Row::Choice) {
            if (r.at + way >= 0 && r.at + way < (int)r.values.size()) press(r, 0, way);
        }
        else if (r.kind == Row::Slider) slide(r.at + way * kSliderStep);
        else if (r.kind == Row::Open && way > 0) press(r, 0, 0);
        else if (r.kind == Row::Title && way < 0) go_back();
        else if (r.kind == Row::Slot && (way > 0 ? r.second : r.first)) sub_ = way > 0;
        return;
    }
    case Input::Ok:
        if (zone_ == kTabs) return corner_ != Corner::None ? corner_asked(corner_) : move(1);
        if (zone_ == kFoot) return foot_ ? go_back() : quit_asked();
        if (row_ >= 0 && row_ < (int)rows_.size()) press(rows_[row_], sub_, 1);
    }
}

void SettingsView::wheel(float lines) {
    if (asking_) dialog_.scroll(-3 * lines);
    else scroll_ -= lines * px(60);
}

void SettingsView::pointer(float x, float y, bool down, bool was_down) {
    if (asking_) {
        const int i = dialog_.at(x, y);
        if (down && !was_down) dialog_.pressed = i;
        if (i >= 0 && (dialog_.pressed < 0 || dialog_.pressed == i)) dialog_.focus = i;
        if (!down && was_down) {
            const bool same = i >= 0 && i == dialog_.pressed;
            dialog_.pressed = -1;
            if (same) answer(i);
        }
        return;
    }
    if (sliding_ && (row_ != slid_row_ || turn_ != slid_turn_ || rows_[row_].kind != Row::Slider)) sliding_ = held_ = false, dragged_ = true;
    if (sliding_ && was_down) {
        if (down) slide_to(x);
        else sliding_ = held_ = false;
        return;
    }
    if (down && was_down) {
        if (held_ && (dragged_ || std::abs(y - press_y_) > px(12))) {
            dragged_ = true;
            scroll_ = press_scroll_ + press_y_ - y;
        }
        return;
    }
    int tab = -1, foot = -1, row = -1, sub = 0;
    for (size_t i = 0; i < tab_at_.size(); i++)
        if (tab_at_[i].contains(x, y)) tab = (int)i;
    for (int i = 0; i < 2; i++)
        if (foot_at_[i].contains(x, y)) foot = i;
    if (view_.contains(x, y))
        for (size_t i = 0; i < places_.size(); i++)
            if (can((int)i) && places_[i].all.contains(x, y)) row = (int)i;
    if (row >= 0 && rows_[row].kind == Row::Slot) sub = rows_[row].second && places_[row].second.contains(x, y) ? 1 : rows_[row].first && places_[row].button.contains(x, y) ? 0 : -1;
    if (row >= 0 && sub >= 0) {
        zone_ = kRows;
        row_ = row;
        sub_ = sub;
    } else if (foot >= 0) {
        zone_ = kFoot;
        foot_ = foot;
    }
    const bool info = info_at_.contains(x, y), music = on_music && music_at_.contains(x, y), before = row >= 0 && rows_[row].kind == Row::Choice && places_[row].button.contains(x, y) && x < places_[row].button.cx();
    const Target target{turn_, row, sub, tab, foot, info, music, before};
    if (down) {
        pressed_ = target;
        held_ = view_.contains(x, y);
        dragged_ = false;
        press_y_ = y;
        press_scroll_ = scroll_;
        sliding_ = row >= 0 && rows_[row].kind == Row::Slider && places_[row].button.contains(x, y);
        slid_row_ = row_;
        slid_turn_ = turn_;
        if (sliding_) slide_to(x);
        return;
    }
    if (!was_down) return;
    const bool click = !dragged_ && target == pressed_;
    held_ = dragged_ = false;
    if (!click) return;
    if (info) return corner_asked(Corner::Info);
    if (music) return corner_asked(Corner::Music);
    if (tab >= 0) return choose_tab(tab);
    if (foot >= 0) return foot ? go_back() : quit_asked();
    if (row < 0 || sub < 0) return;
    press(rows_[row], sub, before ? -1 : 1);
}

float SettingsView::row_height(const Row& r, float width) const {
    const auto tall = [&](const std::string& s, float size, float room) {
        if (s.empty()) return 0.0f;
        const std::u32string t = wide(s);
        return (float)wrap(font(kGame, t), t, sp(size), room).size() * sp(size) * kLine;
    };
    if (r.kind == Row::Heading || r.kind == Row::Title) return sp(r.kind == Row::Title ? kHeadBig : kHeadSize) * kLine + px(12);
    if (r.kind == Row::Note) return px(r.art_height) + tall(r.label, kHintSize, width - px(24)) + px(18);
    const float buttons = r.kind == Row::Slot ? 2 * value_width_ + px(10) + px(kPictureWide + 16) : r.kind == Row::Open && r.values.empty() ? px(kValue) * kOpen : value_width_;
    const float room = width - px(32) - px(12) - buttons;
    return std::max({px(kLeastRow), r.kind == Row::Slot ? px(kPictureTall + 16) : 0, tall(r.label, kTitleSize, room) + tall(r.hint, kHintSize, room) + px(16)});
}

float SettingsView::band_width(const Row& r) const {
    const std::u32string t = wide(r.label);
    const float size = sp(r.kind == Row::Title ? kHeadBig : kHeadSize);
    return font(kGame, t).width(t, size) + px(kBandLeft + kBandRight) + (r.kind == Row::Title ? size + px(6) : 0);
}

float SettingsView::value_need(const Row& r, const std::string& value) const {
    const std::u32string t = wide(value);
    const float tall = px(kValue), arrows = r.kind == Row::Choice ? 2 : r.kind == Row::Open ? 1 : 0;
    return font(kGame, t).width(t, tall * kValueText) + (2 * kValuePad + arrows * kArrow) * tall + 2;
}

void SettingsView::draw_value(Canvas& c, Rect at, const std::string& text, bool left, bool right, bool focused, bool down, float dim) const {
    const Rect plate = scaled(at, focused ? 1 : kRest);
    art_button(c, {}, plate, 0, d_, focused, down, dim);
    const Color ink = faded(focused && !down ? kOnArt : kWhite, dim);
    const float h = at.h, pad = kValuePad * h, box = kArrow * h;
    const auto arrow = [&](float x, float way) {
        const float w = 0.42f * box, half = 0.36f * box, y = at.cy();
        c.polygon({{x - way * w / 2, y - half}, {x + way * w / 2, y}, {x - way * w / 2, y + half}}, ink);
    };
    if (text.empty()) return arrow(at.cx(), left ? -1 : 1);
    if (left) arrow(at.x + pad + box / 2, -1);
    if (right) arrow(at.right() - pad - box / 2, 1);
    const std::u32string t = wide(text);
    const float x0 = at.x + pad + (left ? box : 0), x1 = at.right() - pad - (right ? box : 0);
    centred(c, t, kGame, {x0, at.y, x1 - x0, h}, h * kValueText * font(kGame, t).height(1), ink, 0);
}

void SettingsView::draw_slider(Canvas& c, Rect at, const std::string& text, int level, bool focused) const {
    const Rect b = scaled(at, focused ? 1 : kRest);
    art_button(c, {}, b, 0, d_, false, true);
    c.push_clip({b.x, b.y, b.w * (float)level / 100, b.h});
    art_button(c, {}, b, 0, d_, focused, false);
    c.pop_clip();
    const std::u32string t = wide(text);
    centred(c, t, kGame, at, at.h * kValueText * font(kGame, t).height(1), kWhite, kOnArt);
}

void SettingsView::draw_band(Canvas& c, const Row& r, Rect at) const {
    green_plate(c, at, px_);
    const std::u32string t = wide(r.label);
    const float size = sp(r.kind == Row::Title ? kHeadBig : kHeadSize);
    float x = at.x + px(kBandLeft);
    if (r.kind == Row::Title) {
        const float w = 0.42f * size, half = 0.36f * size, middle = x + size / 2;
        c.polygon({{middle + w / 2, at.cy() - half}, {middle - w / 2, at.cy()}, {middle + w / 2, at.cy() + half}}, kWhite);
        x += size + px(6);
    }
    centred(c, t, kGame, {x, at.y, at.right() - px(kBandRight) - x + 1, at.h}, size * font(kGame, t).height(1), kWhite, kGreenEdge);
}

void SettingsView::draw_row(Canvas& c, const Row& r, const Place& at, bool focused) const {
    const Rect& b = at.all;
    const float dim = r.enabled ? 1 : kDisabled;
    if (r.kind == Row::Heading || r.kind == Row::Title) return draw_band(c, r, b);
    if (focused && r.kind != Row::Slot) c.round(b, 14 * d_, kGlow);
    const auto text = [&](const std::string& s, float size, Color ink, float x, float y, float room) {
        const std::u32string t = wide(s);
        const Font& f = font(kGame, t);
        for (const std::u32string& line : wrap(f, t, sp(size), room)) {
            f.draw(c, line, x, y + (sp(size) * kLine - f.height(sp(size))) / 2, sp(size), faded(ink, dim), faded(ink, dim));
            y += sp(size) * kLine;
        }
        return y;
    };
    if (r.changed()) c.round({b.x + px(5), b.cy() - px(kDot / 2), px(kDot), px(kDot)}, px(kDot / 2), kDotColour);
    if (r.kind == Row::Note) {
        if (r.art) r.art(c, {b.x, b.y, b.w, px(r.art_height)});
        text(r.label, kHintSize, kInk, b.x + px(12), b.y + px(4 + r.art_height), b.w - px(24));
        return;
    }
    float x = b.x + px(16);
    if (r.kind == Row::Slot) {
        const Rect frame{x, b.cy() - px(kPictureTall) / 2, px(kPictureWide), px(kPictureTall)};
        c.fill(frame, 0x33000000);
        if (r.picture) c.image(r.picture, frame);
        x = frame.right() + px(16);
    }
    const float room = at.button.x - px(12) - x;
    const auto lines = [&](const std::string& s, float size) {
        const std::u32string t = wide(s);
        return s.empty() ? 0.0f : (float)wrap(font(kGame, t), t, sp(size), room).size() * sp(size) * kLine;
    };
    float y = b.cy() - (lines(r.label, kTitleSize) + lines(r.hint, kHintSize)) / 2;
    y = text(r.label, kTitleSize, kInk, x, y, room);
    if (!r.hint.empty()) text(r.hint, kHintSize, kHintInk, x, y, room);
    const bool down = focused && held_ && !dragged_;
    switch (r.kind) {
    case Row::Toggle: return draw_value(c, at.button, r.values[r.at], false, false, focused, down, r.at ? dim : dim * kOff);
    case Row::Choice: return draw_value(c, at.button, r.values[r.at], true, true, focused, down, dim);
    case Row::Slider: return draw_slider(c, at.button, r.values[0], r.at, focused);
    case Row::Open: return draw_value(c, at.button, r.values.empty() ? "" : r.values[0], false, true, focused, down, dim);
    case Row::Delete: {
        const std::u32string t = wide(r.values[0]);
        const float cell = px(kValue) * kValueText * font(kGame, t).height(1);
        art_button(c, {"", Button::Red}, at.button, 0, d_, focused, down, dim);
        return centred(c, t, kGame, at.button.inset(px(kValue) * kValuePad, 0), cell, focused && !down ? kOnArt : kWhite, 0);
    }
    case Row::Slot:
        if (r.first) draw_value(c, at.button, r.values[0], false, false, focused && !sub_, down);
        return draw_value(c, at.second, r.values[1], false, false, focused && sub_, down, r.second ? 1 : kDisabled);
    default: return;
    }
}

void SettingsView::draw_tabs(Canvas& c, Rect page, float tall, float start, float end) {
    const int n = (int)tabs.size();
    std::vector<std::u32string> names;
    std::vector<float> w;
    for (const Tab& t : tabs) {
        names.push_back(wide(t.name));
        w.push_back(font(kGame, names.back()).width(names.back(), 1));
    }
    const float margin = tall * 0.2f, gap = tall * kGap, avail = end - start - (float)(n - 1) * gap;
    cell_ = tall * kTabText;
    for (int chosen = 0; chosen < n; chosen++) {
        float sum = 0, margins = 0;
        for (int i = 0; i < n; i++) {
            sum += w[i] * (i == chosen ? kChosenText * kChosenPlate : 1);
            margins += 2 * margin * (i == chosen ? kChosenPlate : 1);
        }
        cell_ = std::min(cell_, (avail - margins) / sum);
    }
    tab_at_.clear();
    float x = start;
    for (int i = 0; i < n; i++) {
        const bool on = i == tab_, focused = on && zone_ == kTabs && corner_ == Corner::None;
        const float text = cell_ * (on ? kChosenText : 1), width = (w[i] * text + 2 * margin) * (on ? kChosenPlate : 1), h = tall * (on ? kChosenHeight : 1);
        const Rect at{x, page.y + (tall * kChosenHeight - h) / 2, width, h};
        art_button(c, {"", on ? Button::Main : Button::Normal}, at, 0, d_, focused, false);
        centred(c, names[i], kGame, at, text * font(kGame, names[i]).height(1), on ? kOnArt : kWhite, 0);
        if (focused) marked_ = at;
        tab_at_.push_back(at);
        x += width + gap;
    }
}

void SettingsView::draw_corners(Canvas& c, float tall) {
    const Corner chosen = zone_ == kTabs ? corner_ : Corner::None;
    info_at_ = {c.width() - kEdge * d_ - tall, kEdge * d_, tall, tall};
    art_button(c, {.picture = "setup_help.png"}, info_at_, 0, d_, chosen == Corner::Info, false);
    if (chosen == Corner::Info) marked_ = info_at_;
    music_at_ = {};
    if (!on_music) return;
    music_at_ = {kEdge * d_, kEdge * d_, tall, tall};
    music_button(c, music_at_, music_on, chosen == Corner::Music ? kPictureChosen : kWhite, scene_ && scene_->ready() && scene_->cross().w ? sprites_.image(scene_->cross()) : nullptr);
    if (chosen == Corner::Music) marked_ = music_at_;
}

void SettingsView::draw_foot(Canvas& c, Rect page, float tall) {
    const std::string names[] = {quit, back};
    for (int i = 0; i < 2; i++) {
        const std::u32string t = wide(names[i]);
        const Font& f = font(kGame, t);
        const float w = f.width(t, cell_) + 0.6f * tall;
        const bool chosen = zone_ == kFoot && foot_ == i;
        foot_at_[i] = {i ? page.right() - w : page.x, page.bottom() - tall, w, tall};
        art_button(c, {"", i ? Button::Normal : Button::Red}, foot_at_[i], 0, d_, chosen, false);
        centred(c, t, kGame, foot_at_[i], cell_ * f.height(1), chosen ? kOnArt : kWhite, 0);
        if (chosen) marked_ = foot_at_[i];
    }
}

void SettingsView::draw_background(Canvas& c) {
    c.fill({0, 0, c.width(), c.height()}, kPage);
    if (!background_) return;
    const float k = kCloser * std::max(c.width() / (float)background_->w, c.height() / (float)background_->h), w = k * (float)background_->w, h = k * (float)background_->h;
    const float sway = (kCloser - 1) / 2 / kCloser;
    c.image(background_, {(c.width() - w) / 2 + sway * w * std::sin(seconds_ * 2 * kPi / kSwayX), (c.height() - h) / 2 + sway * h * std::sin(seconds_ * 2 * kPi / kSwayY), w, h});
}

void SettingsView::draw_cast(Canvas& c, Rect card) {
    if (!scene_ || !scene_->ready()) return;
    const Rect &quit = foot_at_[0], &back = foot_at_[1];
    scene_->place_menu(c.width(), c.height(), {card.x, card.y, card.w, card.h}, {quit.right(), quit.y, back.x - quit.right(), quit.h}, quit.h * kGap);
    scene_->draw(seconds_, sprites_.all, sprites_.corners);
    sprites_.forget(scene_->gone());
    sprites_.draw(c);
}

void SettingsView::draw(Canvas& c, float seconds) {
    seconds_ = seconds;
    const float w = c.width(), h = c.height(), unit = std::min(w / 1280, h / 720);
    px_ = unit * 1.309f;
    d_ = std::min(w / 832, h / 468);
    draw_background(c);
    const auto dialog = [&] { dialog_.draw(c, question_, d_, seconds, {}, text_scale); };
    if (bare) {
        if (asking_) dialog();
        return;
    }
    marked_ = {};
    const float top = std::max(h / 2 - kHalf * unit, kEdge * unit) + kTabTop * unit, bottom = std::min(h / 2 + kHalf * unit, h - kEdge * unit) - kFootGap * unit, tall = kTab * unit;
    const Rect page{kSide * unit, top, w - 2 * kSide * unit, bottom - top};
    // the tabs and the feet are drawn after the cast, which stands between the feet and beside the card
    const float card_top = page.y + tall * kChosenHeight + kTabTop * unit;
    const Rect frame{page.x, card_top, page.w, page.bottom() - tall - kFootGap * unit - card_top};
    draw_cast(c, frame);
    draw_corners(c, tall);
    draw_tabs(c, page, tall, std::max(page.x, music_at_.right() + tall * kGap), std::min(page.right(), info_at_.x - tall * kGap));
    draw_foot(c, page, tall);

    Rect in = frame;
    if (const NinePatch box = nine_patch("setup_box.9.png"); box.image) {
        const float k = kBox * d_;
        c.nine(box, frame, k, kCard);
        in = {frame.x + box.content.x * k, frame.y + box.content.y * k, frame.w - ((float)box.image->w - box.content.w) * k, frame.h - ((float)box.image->h - box.content.h) * k};
    }
    view_ = in;

    const float gutter = 38 * unit, left = in.x + gutter / 2, width = in.w - 1.5f * gutter, button = px(kValue);
    const float before = value_width_;
    value_width_ = px(kLeastValue);
    for (const Row& r : rows_)
        for (const std::string& v : r.values) value_width_ = std::max(value_width_, value_need(r, v));
    value_width_ = std::min(value_width_, px(kWidestValue));
    if (heights_for_ != width || before != value_width_) heights_.clear();
    heights_for_ = width;
    const bool measured = heights_.size() == rows_.size();
    content_ = px(kRowGap);
    for (size_t i = 0; i < rows_.size(); i++) {
        const Row& r = rows_[i];
        if (!measured) heights_.push_back(row_height(r, width - (r.indent ? px(kIndent) : 0)));
        content_ += heights_[i] + px(kRowGap) + (i && r.kind == Row::Heading ? px(kSectionGap) : 0);
    }
    if (anchor_ >= 0 && anchor_ < (int)rows_.size()) scroll_ += top_of(anchor_) - anchor_top_;
    anchor_ = -1;
    if (reveal_ && zone_ == kRows && row_ >= 0) {
        const float y = top_of(row_), space = px(12);
        if (y - space < scroll_ || row_ <= 1) scroll_ = row_ <= 1 ? 0 : y - space;
        if (y + heights_[row_] + space > scroll_ + view_.h) scroll_ = y + heights_[row_] + space - view_.h;
    }
    reveal_ = false;
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, content_ - view_.h));

    const float t = std::clamp((seconds - slide_from_) / kSlide, 0.0f, 1.0f), slide = (float)slide_way_ * view_.w * (1 - t * t * (3 - 2 * t));
    places_.assign(rows_.size(), {});
    c.push_clip(view_);
    float y = view_.y + px(4) - scroll_;
    for (size_t i = 0; i < rows_.size(); i++) {
        const Row& r = rows_[i];
        if (i && r.kind == Row::Heading) y += px(kSectionGap);
        const float indent = r.indent ? px(kIndent) : 0;
        const bool band = r.kind == Row::Heading || r.kind == Row::Title, focused = zone_ == kRows && row_ == (int)i;
        Place& p = places_[i];
        p.all = {left + indent + slide, y, band ? std::min(width, band_width(r)) : width - indent, heights_[i]};
        const float right = p.all.right() - px(16), by = p.all.cy() - button / 2;
        if (r.kind == Row::Slot) {
            p.second = {right - value_width_, by, value_width_, button};
            p.button = {p.second.x - px(10) - value_width_, by, value_width_, button};
        } else {
            const float bw = r.kind == Row::Open && r.values.empty() ? button * kOpen : value_width_;
            p.button = {right - bw, by, bw, button};
        }
        if (p.all.bottom() > view_.y && p.all.y < view_.bottom()) draw_row(c, r, p, focused);
        if (focused) marked_ = r.kind != Row::Slot ? p.all : sub_ ? p.second : p.button;
        y += heights_[i] + px(kRowGap);
    }
    c.pop_clip();
    scroll_bar(c, view_, content_, scroll_, px_);
    if (marked_.w > 0) {
        const float room = 10 * d_;
        c.push_clip(zone_ == kRows ? view_.inset(-room, -room) : Rect{0, 0, w, h});
        selection_mark(c, marked_, d_);
        c.pop_clip();
    }
    if (!asking_) return;
    c.fill({0, 0, w, h}, kDim);
    dialog();
}

}  // namespace ui
