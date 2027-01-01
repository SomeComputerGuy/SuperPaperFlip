// What the pages of the options are made of (menu.cpp, controls_menu.cpp, update_menu.cpp).
#pragma once
#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "../ui/settings_view.h"
#include "../ui/texts.h"
#include "menu.h"
#include "options.h"
#include "profiles.h"

namespace desktop::menu {

using ui::Row;
using ui::text;

extern ui::SettingsView g_view;
void want(Wish wish);
SDL_Window* window();         // the menu's
void refill();                // the page that is shown, if one is: what it says has changed
std::string date(SDL_Time time);  // as the system writes it
std::string region(const std::string& game);  // of its ID: "USA"
std::string resolution_name(int lines);

inline std::vector<std::string> on_off() { return {text("opt_off"), text("opt_on")}; }

#ifdef __APPLE__
inline std::string fullscreen_key() { return text("pc_fullscreen_mac"); }
#else
inline std::string fullscreen_key() { return "F11"; }
#endif

inline Row heading(const char* name) { return {.kind = Row::Heading, .label = text(name)}; }
inline Row title(const char* name) { return {.kind = Row::Title, .label = text(name)}; }

inline Row toggle(const char* label, const char* hint, const char* option, bool usual) {
    return {.kind = Row::Toggle, .label = text(label), .hint = hint ? text(hint) : "", .values = on_off(), .at = options::number(option, usual) != 0, .act = [option](int on) { options::set(option, on); },
            .usual = profiles::usual(option, usual) != 0};
}

template <size_t N>
Row choice(const char* label, const char* hint, const char* option, const int (&numbers)[N], std::vector<std::string> names, int usual) {
    const auto* at = std::ranges::find(numbers, options::number(option, usual));
    const auto* standard = std::ranges::find(numbers, profiles::usual(option, usual));
    return {.kind = Row::Choice, .label = text(label), .hint = text(hint), .values = std::move(names), .at = at == std::end(numbers) ? 0 : (int)(at - numbers),
            .act = [option, &numbers](int i) { options::set(option, numbers[i]); }, .usual = standard == std::end(numbers) ? -1 : (int)(standard - numbers)};
}

ui::Rows with_reset(ui::Rows page);  // the page and, if it has options, "Reset this page"

inline Row page(const char* label, const std::string& hint, ui::Rows rows) {
    return {.kind = Row::Open, .label = text(label), .hint = hint, .act = [rows = with_reset(std::move(rows))](int) { g_view.open(rows); }};
}

inline void ask_titled(const std::string& head, const std::string& words, std::vector<ui::Button> buttons, std::function<void(int)> answer) {
    ui::Dialog q;
    q.title = head;
    q.text = words;
    q.buttons = std::move(buttons);
    g_view.ask(std::move(q), std::move(answer));
}

inline void ask(const char* head, const std::string& words, std::vector<ui::Button> buttons, std::function<void(int)> answer) {
    ask_titled(head ? text(head) : "", words, std::move(buttons), std::move(answer));
}

inline void sure(const char* head, const std::string& words, const char* go, std::function<void()> then) {
    ask(head, words, {{text("opt_cancel"), ui::Button::Cancel}, {text(go), ui::Button::Red}}, [then](int i) {
        if (i == 1) then();
    });
}

inline void tell_now(const std::string& words, const char* head = nullptr) { ask(head, words, {{text("opt_ok"), ui::Button::Close}}, nullptr); }

}  // namespace desktop::menu
