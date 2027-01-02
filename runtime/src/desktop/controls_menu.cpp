#include "controls_menu.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

#include "../ui/pad_picture.h"
#include "controls.h"
#include "menu_audio.h"
#include "rows.h"
#include "teach.h"

namespace desktop::controls_menu {
namespace {

using namespace menu;
using button_names::Pad;
using pad_map::kNone, pad_map::Map;
using ui::Button;

constexpr float kPicture = 184, kLesson = 160, kSticks = 230;

enum class Mode { None, Button, Key, Try, Wait, Lesson } g_mode = Mode::None;
int g_function = 0;               // whose button or key is being chosen
int g_captured = kNone;           // the button that was pressed for it, or tried last
SDL_JoystickID g_captured_on = 0;
Pad g_pad;                        // that is being set up
std::set<int> g_down;             // its buttons
std::optional<teach::Lesson> g_lesson;
bool g_let_go = false;            // the press that brought the offer

struct PadPage {  // the open page, if it is one about a controller
    size_t depth = 0;
    int tab = 0;
    bool sticks = false;
    Pad pad;

    bool shown() const { return depth && depth == g_view.depth() && tab == g_view.tab(); }
} g_page;

const Pad& page_for_last(bool sticks) {
    g_page = {g_view.depth(), g_view.tab(), sticks, controls::last()};
    return g_page.pad;
}

void forget_presses() {
    for (controls::Press p; controls::next(p);) {}
}

void capture(Mode mode, int function, const std::string& words) {
    g_mode = mode;
    g_function = function;
    g_captured = kNone;
    forget_presses();
    ask_titled(button_names::functions()[function], words, {{text("opt_cancel"), Button::Cancel}}, [](int) { g_mode = Mode::None; });
}

void captured() {
    g_mode = Mode::None;
    g_view.dismiss();
    g_view.refill();
}

// The one that was chosen: another function may have it, which then loses it or gets one in its place.
void change(const Map& map, int code, const Map& usual, const std::function<std::string(int)>& name, std::function<void(const Map&)> keep) {
    captured();
    const std::vector<std::string> names = button_names::functions();
    if (map.shuts_settings(g_function, code, usual))
        return ask_titled(names[g_function], text("button_settings_stay", {name(code), names[map.function(code)]}), {{text("opt_ok"), Button::Close}}, nullptr);
    Map after = map;
    after.assign(g_function, code, usual);
    const auto go = [keep = std::move(keep), after] {
        keep(after);
        menu_audio::play(ui::Sound::Decide);
        g_view.refill();
    };
    const int loser = map.loses(g_function, code, usual);
    if (loser == kNone) return go();
    std::string words = text("button_taken", {name(code), names[loser], names[g_function]});
    if (const int back = after.lent[loser]; back != kNone) words += "\n" + text("button_back", {names[loser], name(back), names[after.function(back)]});
    ask_titled(names[g_function], words, {{text("opt_cancel"), Button::Cancel}, {text("button_take"), Button::Normal}}, [go](int i) {
        if (i == 1) go();
    });
}

void choose_button(const Pad& pad, int button) {
    change(controls::map(pad), button, button_names::usual(pad), [&](int b) { return button_names::mark(pad, b); }, [pad](const Map& map) { controls::keep(pad, map); });
}

void choose_key(int code) { change(controls::keys(), code, pad_map::usual_keys(), button_names::key, controls::keep_keys); }

std::string pad_note(const Pad& pad) { return pad.name.empty() ? "" : text("cs_buttons_for", {pad.name}) + "\n\n"; }

void head(std::vector<Row>& rows, int function) {
    if (function != pad_map::kFast) return;
    rows.push_back(heading("opt_group_shortcuts"));
    rows.push_back({.kind = Row::Note, .label = text("shortcuts_note")});
}

Row back_to_usual(std::function<void()> keep) {
    return {.kind = Row::Open, .label = text("opt_buttons_reset"), .act = [keep = std::move(keep)](int) {
                keep();
                g_view.refill();
            }};
}

std::string now_on(const Pad& pad, const Map& map, int f, std::string (*name)(const Pad&, int)) {
    if (map.code[f] == kNone && f == pad_map::kPointer && !pad.key.empty() && !pad.one_stick) return text("pad_right_stick");
    return map.code[f] == kNone && f == pad_map::kMap && pad.wii_remote ? button_names::kMapOnRemote : name(pad, map.code[f]);
}

std::vector<Row> buttons_page() {
    const Pad& pad = page_for_last(false);
    const Map map = controls::map(pad);
    std::vector<Row> rows = {title("opt_buttons"), {.kind = Row::Note, .label = pad_note(pad) + text("opt_buttons_note")}};
    const std::vector<std::string> names = button_names::functions();
    for (const int f : pad_map::kOrder) {
        head(rows, f);
        rows.push_back({.kind = Row::Open, .label = names[f], .values = {now_on(pad, map, f, button_names::mark)}, .act = [f](int) {
                            const Pad pad = controls::last();
                            capture(Mode::Button, f, text("opt_buttons_press", {button_names::functions()[f], now_on(pad, controls::map(pad), f, button_names::place)}));
                        }});
    }
    if (map != button_names::usual(pad)) rows.push_back(back_to_usual([] { controls::keep(controls::last(), button_names::usual(controls::last())); }));
    return rows;
}

std::vector<Row> keys_page() {
    const Map map = controls::keys();
    std::vector<Row> rows = {title("opt_keys"), {.kind = Row::Note, .label = text("pc_keys_note", {fullscreen_key()}) + "\n\n" + text("mouse_note")}};
    const std::vector<std::string> names = button_names::functions();
    for (const int f : pad_map::kOrder) {
        if (f == pad_map::kOptions || f == pad_map::kOptionsToo) continue;
        head(rows, f);
        std::string key = button_names::key(map.code[f]);
        for (const int more : pad_map::more_keys(map, f)) key += ", " + button_names::key(more);
        rows.push_back({.kind = Row::Open, .label = names[f], .values = {key}, .act = [f, key](int) { capture(Mode::Key, f, text("opt_keys_press", {button_names::functions()[f], key})); }});
    }
    if (map != pad_map::usual_keys()) rows.push_back(back_to_usual([] { controls::keep_keys(pad_map::usual_keys()); }));
    return rows;
}

// ---- setting up a controller: by place or by letters, then its picture and what each button does

constexpr int kPlaces[ui::PadPicture::kPlaces] = {
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    pad_map::kLeftTrigger, pad_map::kRightTrigger, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT};

ui::PadPicture picture(const std::string& note) {
    static constexpr const char* kTags[pad_map::kPointUp] = {"2", "1", "A", "1+2", "A", "\u2248", "\u2248", "...", "", "\u2212", "", "\u2191", "\u2193", "\u2190", "\u2192"};  // of the Remote
    const Map map = controls::map(g_pad);
    ui::PadPicture p;
    p.shapes = button_names::is_sony(g_pad);
    p.note = note;
    for (int i = 0; i < ui::PadPicture::kPlaces; i++) {
        const int f = map.function(kPlaces[i]);
        p.buttons[i] = {i < ui::PadPicture::Up ? button_names::short_mark(g_pad, kPlaces[i]) : "",
                        f == kNone ? "\u2014" : f == pad_map::kOptions || f == pad_map::kOptionsToo ? text("menu_button_settings") : f >= pad_map::kPointUp ? "..." : kTags[f], g_down.contains(kPlaces[i])};
    }
    return p;
}

std::string use(int button) {
    const int f = controls::map(g_pad).function(button);
    return button_names::mark(g_pad, button) + ": " + (f == kNone ? text("cs_nothing") : button_names::functions()[f]);
}

bool letters_differ() { return !button_names::is_sony(g_pad) && button_names::by_place(g_pad) != button_names::usual(g_pad); }

ui::Dialog try_page() {
    const std::string done = button_names::mark(g_pad, SDL_GAMEPAD_BUTTON_START);
    const bool change = letters_differ(), says = change && !button_names::short_mark(g_pad, SDL_GAMEPAD_BUTTON_BACK).empty();
    ui::Dialog p;
    p.title = text("cs_try_title");
    p.text = says ? text("cs_try_text", {done, button_names::mark(g_pad, SDL_GAMEPAD_BUTTON_BACK)}) : text("cs_try_only", {done});
    p.art = [now = picture(g_captured == kNone ? "" : use(g_captured))](ui::Canvas& c, ui::Rect to) { now.draw(c, to); };
    p.art_height = kPicture;
    if (change) p.buttons = {{text("cs_change"), Button::Normal}};
    p.buttons.push_back({text("cs_done"), Button::Main});
    p.first = p.cancel = (int)p.buttons.size() - 1;
    return p;
}

void end() {
    g_mode = Mode::None;
    g_view.refill();
}

void layout();

void try_it() {
    g_mode = Mode::Try;
    g_captured = kNone;
    g_down.clear();
    forget_presses();
    ui::Dialog p = try_page();
    const int done = p.first;
    g_view.ask(std::move(p), [done](int i) { i == done ? end() : layout(); });
}

void layout() {
    g_mode = Mode::None;
    if (!letters_differ()) return try_it();
    const Map usual = button_names::usual(g_pad), place = button_names::by_place(g_pad), now = controls::map(g_pad);
    ui::Dialog p;
    p.title = text("cs_title");
    p.text = g_pad.name + "\n\n" + text("cs_face_text");
    p.buttons = {{text("cs_face_letters"), Button::Normal}, {text("cs_face_position"), Button::Normal}};
    p.first = now.code[pad_map::kJump] == usual.code[pad_map::kJump] ? 0 : 1;
    p.cancel = -1;
    g_view.ask(std::move(p), [=](int i) {
        if (i < 0) return end();
        controls::keep(g_pad, pad_map::with_faces(now, i == 0 ? usual : place, usual));
        try_it();
    });
}

void try_press(const controls::Press& p) {
    if (p.pad != g_pad.id) {  // switched off and on, it has another number
        const Pad now = controls::last();
        if (now.id != p.pad || now.key != g_pad.key) return;
        g_pad = now;
        g_down.clear();
    }
    if (p.down) {
        g_down.insert(p.button);
        g_captured = p.button;
    } else g_down.erase(p.button);
    const bool done = p.button == SDL_GAMEPAD_BUTTON_START;
    if (p.down || (!done && (p.button != SDL_GAMEPAD_BUTTON_BACK || !letters_differ()))) return g_view.say(try_page());
    // as it is let go, so that the menu does not hear it
    menu_audio::play(ui::Sound::Decide);
    g_view.dismiss();
    done ? end() : layout();
}

// ---- one that SDL does not know: its buttons are pressed one after another, then it is set up like the others

static_assert(teach::kPlaces == ui::PadPicture::kPlaces);

ui::Dialog lesson_page() {
    static constexpr const char *kStickWays[] = {"left_stick_way", "right_stick_way"}, *kWays[] = {"\u2192", "\u2191"};
    const int step = g_lesson->step(), stick = step - teach::kPlaces;
    ui::PadPicture picture;
    if (stick < 0) picture.buttons[step].lit = true;
    else picture.buttons[stick < 2 ? ui::PadPicture::L3 : ui::PadPicture::R3] = {"", kWays[stick % 2], true};
    ui::Dialog p;
    p.title = text("teach_step", {std::to_string(step + 1), std::to_string(teach::kSteps)});
    p.text = (stick < 0 ? button_names::place({}, kPlaces[step]) : text(kStickWays[stick / 2], {kWays[stick % 2]})) + "\n" + text("teach_step_text");
    p.art = [picture](ui::Canvas& c, ui::Rect to) { picture.draw(c, to); };
    p.art_height = kLesson;
    p.buttons = {{text("opt_cancel"), Button::Cancel}, {text("teach_skip"), Button::Normal}};
    p.first = 1;
    return p;
}

void show_lesson();

void next_step() {
    if (g_lesson->step() < teach::kSteps) return g_view.asking() ? g_view.say(lesson_page()) : show_lesson();
    g_view.dismiss();
    const teach::Lesson done = *std::exchange(g_lesson, std::nullopt);
    g_mode = Mode::None;
    if (done.table().empty()) return ask("teach_title", text("teach_too_few"), {{text("opt_ok"), Button::Close}}, [](int) { end(); });
    done.keep();
    controls::taught(done.id());
    g_pad = controls::about(done.id());
    try_it();
}

void show_lesson() {
    g_view.ask(lesson_page(), [](int i) {
        if (i != 1) return end();
        g_lesson->skip();
        next_step();
    });
}

void begin_lesson(SDL_JoystickID id) {
    g_mode = Mode::Lesson;
    g_lesson.emplace(id);
    show_lesson();
}

void wait_for_lesson() {
    g_mode = Mode::Wait;
    g_let_go = false;
}

void wait_for_press() {
    if (teach::open_to_lessons().empty()) return ask("teach_title", text("teach_none"), {{text("opt_ok"), Button::Close}}, nullptr);
    wait_for_lesson();
    ask("teach_title", text("teach_begin"), {{text("opt_cancel"), Button::Cancel}}, [](int) { end(); });
}

// ---- the sticks

std::string percent(int n) { return text("opt_volume_percent", {std::to_string(n)}); }

void draw_sticks(ui::Canvas& c, ui::Rect to) {
    const pad_map::Sticks set = controls::sticks(g_page.pad);
    ui::StickPicture picture;
    for (int i = 0; i < 2; i++) {
        const pad_map::Zone& zone = i ? set.right : set.left;
        const pad_map::Push raw = controls::stick(g_page.pad.id, i), game = pad_map::scaled(raw, zone);
        const auto far = [](const pad_map::Push& p) { return percent((int)std::lround(std::min(1.0f, std::hypot(p.x, p.y)) * 100)); };
        picture.sticks[i] = {raw.x, -raw.y, (float)zone.dead / 100, (float)zone.full / 100, text(i ? "stick_right" : "stick_left"), text("stick_shows", {far(raw), far(game)})};
    }
    picture.draw(c, to);
}

Row stick_row(const char* label, bool right, bool full) {
    const auto number = [right, full](pad_map::Sticks& s) -> int& { return full ? (right ? s.right : s.left).full : (right ? s.right : s.left).dead; };
    const int least = full ? pad_map::kFullLeast : 0, most = full ? 100 : pad_map::kDeadMost;
    pad_map::Sticks now = controls::sticks(g_page.pad), usual;
    Row row{.kind = Row::Choice, .label = text(label), .hint = text(label + std::string("_hint")), .at = (number(now) - least) / pad_map::kStickStep,
            .act = [number, least](int i) {
                pad_map::Sticks s = controls::sticks(g_page.pad);
                number(s) = least + i * pad_map::kStickStep;
                controls::keep(g_page.pad, s);
            }, .wrap = false, .usual = (number(usual) - least) / pad_map::kStickStep};
    for (int n = least; n <= most; n += pad_map::kStickStep) row.values.push_back(percent(n));
    return row;
}

std::vector<Row> sticks_page() {
    const Pad& pad = page_for_last(true);
    return {title("opt_sticks"), {.kind = Row::Note, .label = pad_note(pad) + text("sticks_note"), .art = draw_sticks, .art_height = kSticks},
            heading("stick_left"), stick_row("stick_dead", false, false), stick_row("stick_full", false, true),
            heading("stick_right"), stick_row("stick_dead", true, false), stick_row("stick_full", true, true)};
}

Row with_state(Row row, bool usual) {
    row.values = {text(usual ? "opt_buttons_default" : "opt_buttons_custom")};
    return row;
}

Row button_pictures() {
    static constexpr int kStyles[] = {0, 1, 2, 3, 4};
    Row row = choice("opt_button_pictures", "opt_button_pictures_hint", "button_pictures", kStyles, ui::text_list("button_pictures"), 0);
    row.act = [set = row.act](int i) { set(i), controls::show_marks(); };
    return row;
}

std::vector<Row> controller_page() {
    const Pad& pad = page_for_last(false);
    std::vector<Row> rows = {title("opt_page_controller"),
            {.kind = Row::Open, .label = text("cs_title"), .hint = text("cs_menu_hint"), .act = [](int) {
                 g_pad = controls::last();
                 if (g_pad.key.empty()) return ask("cs_title", text("cs_no_controller"), {{text("opt_ok"), Button::Close}}, nullptr);
                 layout();
             }},
            with_state(page("opt_buttons", text("opt_buttons_hint"), buttons_page), controls::map(pad) == button_names::usual(pad)),
            with_state(page("opt_sticks", text("opt_sticks_hint"), sticks_page), controls::sticks(pad) == pad_map::Sticks{}),
            {.kind = Row::Open, .label = text("teach_title"), .hint = text("teach_hint"), .act = [](int) { wait_for_press(); }}};
#ifndef __linux__
    rows.push_back(toggle("pc_wii", "pc_wii_hint", "wii_controllers", false));
#endif
    return rows;
}

}  // namespace

std::vector<Row> rows() {
    g_page = {};
    std::vector<Row> rows = {heading("opt_group_controller"), page("opt_page_controller", text("opt_page_controller_hint"), controller_page), button_pictures(), toggle("opt_hold_again", "opt_hold_again_hint", "hold_again", false), toggle("opt_rumble", "pc_rumble_hint", "rumble", true)};
    if (options::number("rumble", 1)) {
        const auto test = [](int) { controls::test_rumble(); };
        rows.push_back({.kind = Row::Choice, .label = text("opt_rumble_strength"), .values = {text("rumble_weak"), text("rumble_normal"), text("rumble_strong")}, .at = controls::rumble_strength(),
                        .act = [test](int i) {
                            options::set("rumble_strength", i);
                            test(0);
                        }, .wrap = false, .usual = 1});
        if (controls::can_rumble()) rows.push_back({.kind = Row::Open, .label = text("opt_rumble_test"), .act = test});
    }
    rows.push_back(heading("opt_group_keys"));
    rows.push_back(with_state(page("opt_keys", text("opt_keys_hint"), keys_page), controls::keys() == pad_map::usual_keys()));
    return rows;
}

bool event(const SDL_Event& e) {
    if (g_mode == Mode::None) return false;
    if (e.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && e.type <= SDL_EVENT_GAMEPAD_BUTTON_UP) {  // the other controllers work in the menu
        if (g_mode == Mode::Lesson) return e.gbutton.which == g_lesson->id();
        if (g_mode == Mode::Wait) return teach::is_taught(e.gbutton.which);
    }
    if (g_mode == Mode::Key) {
        const int code = e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat    ? (int)e.key.scancode
                         : e.type == SDL_EVENT_MOUSE_BUTTON_DOWN           ? pad_map::kMouse + e.button.button
                         : e.type == SDL_EVENT_MOUSE_WHEEL                 ? controls::wheel_code(e.wheel)
                                                                           : kNone;
        if (code == SDL_SCANCODE_ESCAPE) captured();
        else if (code != kNone && pad_map::key_assignable(code)) return choose_key(code), true;
        return e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL;
    }
    return e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
}

// A button is taken when it is let go, so that the menu does not hear it.
void tick() {
    for (controls::Press p; controls::next(p);) {
        if (g_mode != Mode::Button && g_mode != Mode::Try) continue;
        if (p.button == SDL_GAMEPAD_BUTTON_GUIDE) {
            if (!p.down) captured();
        } else if (g_mode == Mode::Try) try_press(p);
        else if (p.down && g_captured == kNone) {
            g_captured = p.button;
            g_captured_on = p.pad;
        } else if (!p.down && p.button == g_captured && p.pad == g_captured_on && controls::about(p.pad).id) choose_button(controls::about(p.pad), p.button);
    }
    if (g_captured != kNone && !controls::about(g_captured_on).id) g_captured = kNone;
    if (g_mode == Mode::Wait) {
        const SDL_JoystickID id = teach::pressed();
        if (id && g_let_go) begin_lesson(id);
        else g_let_go |= !id;
    } else if (g_mode == Mode::Lesson) {
        if (g_lesson->gone()) {
            g_view.dismiss();
            end();
        } else if (g_lesson->tick()) next_step();
    }
    if (g_mode == Mode::None && g_page.shown() && controls::last().id != g_page.pad.id) g_view.refill();
}

void offer(const Pad& pad) {
    g_pad = pad;
    ui::Dialog p;
    p.title = text("cs_offer_title");
    p.text = text("cs_offer_text", {pad.name});
    p.buttons = {{text("cs_offer_never"), Button::Normal}, {text("cs_offer_later"), Button::Normal}, {text("cs_offer_yes"), Button::Main}};
    p.first = 2;
    p.cancel = 1;
    g_view.ask(std::move(p), [](int i) {
        if (i != 1) controls::set_asked(g_pad);
        if (i == 2) layout();
    });
}

void offer_lesson(SDL_JoystickID unknown) {
    wait_for_lesson();
    ui::Dialog p;
    p.title = text("cs_offer_title");
    p.text = text("teach_offer", {teach::name(unknown)});
    p.buttons = {{text("cs_offer_never"), Button::Normal}, {text("cs_offer_later"), Button::Normal}};
    p.first = p.cancel = 1;
    g_view.ask(std::move(p), [key = teach::key(unknown)](int i) {
        Pad pad;
        pad.key = key;
        if (i == 0) controls::set_asked(pad);
        end();
    });
}

void reset() {
    g_mode = Mode::None;
    g_lesson.reset();
    g_page = {};
}

bool sticks_shown() { return g_page.sticks && g_page.shown(); }

}  // namespace desktop::controls_menu
