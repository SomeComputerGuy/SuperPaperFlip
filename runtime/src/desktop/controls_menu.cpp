#include "controls_menu.h"

#include "controls.h"
#include "menu_audio.h"
#include "rows.h"

namespace desktop::controls_menu {
namespace {

using namespace menu;

constexpr controls::Press kNothing{0, pad_map::kNone, false};

int g_choosing = pad_map::kNone;       // the function whose button is chosen
controls::Press g_pressed = kNothing;  // for it
std::string g_shown;                   // the controller that the rows are about

void choose(int function) {
    const std::string name = controls::function_names()[function];
    g_choosing = function;
    g_pressed = kNothing;
    for (controls::Press p; controls::next(p);) {}
    ask_titled(name, text("opt_buttons_press", {name, controls::mark(function)}), {{text("opt_cancel"), ui::Button::Cancel}}, [](int) { reset(); });
}

void chosen() {
    reset();
    g_view.dismiss();
    g_view.refill();
}

std::vector<Row> buttons_page() {
    const std::string pad = controls::name();
    std::vector<Row> rows = {title("opt_buttons"), {.kind = Row::Note, .label = (pad.empty() ? "" : text("cs_buttons_for", {pad}) + "\n\n") + text("opt_buttons_note")}};
    const std::vector<std::string> names = controls::function_names();
    for (const int f : pad_map::kOrder) rows.push_back({.kind = Row::Open, .label = names[f], .values = {controls::mark(f)}, .act = [f](int) { choose(f); }});
    if (controls::map() != controls::usual())
        rows.push_back({.kind = Row::Open, .label = text("opt_buttons_reset"), .act = [](int) {
                            controls::keep(controls::usual());
                            g_view.refill();
                        }});
    return rows;
}

}  // namespace

std::vector<Row> rows() { return {heading("opt_group_controller"), page("opt_buttons", text("opt_buttons_hint"), buttons_page)}; }

bool takes(const SDL_Event& e) {
    return g_choosing != pad_map::kNone && (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION);
}

// The button is taken when it is let go, so that the menu does not hear it.
void tick() {
    for (controls::Press p; controls::next(p);) {
        if (g_choosing == pad_map::kNone) continue;
        if (p.down) g_pressed = p;
        else if (p.pad == g_pressed.pad && p.button == g_pressed.button) {
            if (p.button != SDL_GAMEPAD_BUTTON_GUIDE) {
                pad_map::Map map = controls::map();
                map.assign(g_choosing, p.button);
                controls::keep(map);
                menu_audio::play(ui::Sound::Decide);
            }
            chosen();
        }
    }
    if (std::string now = controls::name(); g_choosing == pad_map::kNone && now != g_shown) {
        g_shown = std::move(now);
        g_view.refill();
    }
}

void reset() { g_choosing = pad_map::kNone; }

}  // namespace desktop::controls_menu
