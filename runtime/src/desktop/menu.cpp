#include "menu.h"
#include "performance.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "../audio_out.h"
#include "../backup.h"
#include "../best_settings.h"
#include "../live.h"
#include "../on_thread.h"
#include "../runtime.h"
#include "../states.h"
#include "../system/ios.h"
#include "../system/mods.h"
#include "../system/scenes.h"
#include "../ui/assets.h"
#include "../vk/vk_window.h"
#include "apart.h"
#include "best_menu.h"
#include "controls.h"
#include "controls_menu.h"
#include "desktop.h"
#include "file_check.h"
#include "files_menu.h"
#include "folders_menu.h"
#include "last_session.h"
#include "lossless.h"
#include "lost_disc.h"
#include "map_view.h"
#include "menu_audio.h"
#include "menu_painter.h"
#include "overlay.h"
#include "places.h"
#include "rows.h"
#include "update_menu.h"

namespace desktop::menu {

ui::SettingsView g_view;

std::string region(const std::string& game) {
    switch (game.size() > 3 ? game[3] : 0) {
    case 'E': return text("region_usa");
    case 'P': return text("region_eur");
    case 'J': return text("region_jpn");
    case 'K': return text("region_kor");
    default: return game;
    }
}

std::string date(SDL_Time time) {
    SDL_DateTime t;
    if (!SDL_TimeToDateTime(time, &t, true)) return "";
    SDL_DateFormat order = SDL_DATE_FORMAT_YYYYMMDD;
    SDL_TimeFormat clock = SDL_TIME_FORMAT_24HR;
    SDL_GetDateTimeLocalePreferences(&order, &clock);
    char day[32], hour[32];
    if (order == SDL_DATE_FORMAT_DDMMYYYY) SDL_snprintf(day, sizeof day, "%02d.%02d.%d", t.day, t.month, t.year);
    else if (order == SDL_DATE_FORMAT_MMDDYYYY) SDL_snprintf(day, sizeof day, "%d/%d/%d", t.month, t.day, t.year);
    else SDL_snprintf(day, sizeof day, "%d-%02d-%02d", t.year, t.month, t.day);
    if (clock == SDL_TIME_FORMAT_12HR) SDL_snprintf(hour, sizeof hour, "%d:%02d %s", (t.hour + 11) % 12 + 1, t.minute, t.hour < 12 ? "AM" : "PM");
    else SDL_snprintf(hour, sizeof hour, "%02d:%02d", t.hour, t.minute);
    return std::string(day) + " " + hour;
}

namespace {

using Button = ui::Button;

constexpr int kLines[] = {0, 240, 360, 480, 720, 1080, 1440, 2160};  // the console's own are 480; 0: as many as the window has
constexpr int kFrame = 33, kLook = 8, kStick = 20000, kRest = 8000, kPictureWidth = 336;
constexpr Uint64 kRepeatAfter = 400, kRepeatEvery = 110, kPictureLater = 1500, kSavingLeast = 700, kSavingMost = 30000;
constexpr int kMinutes[] = {0, 2, 5, 10}, kTimes[] = {1, 2, 5, 10}, kSpeeds[] = {100, 150, 200}, kTextSizes[] = {85, 100, 115, 130};
constexpr std::chrono::seconds kWriting{30};
constexpr int kBoosts = 15, kUsualTextSize = 1;
constexpr struct {
    const char *code, *name;
} kLanguages[] = {{"en", "English"}, {"fr", "Français"}, {"de", "Deutsch"}, {"it", "Italiano"}, {"es", "Español"}, {"nl", "Nederlands"}, {"pt", "Português"}, {"ru", "Русский"}, {"ja", "日本語"}};

std::shared_ptr<disc::Partition> g_disc;
std::string g_file, g_version;  // of the player's copy
art::Larger g_larger;
std::future<ui::ImagePtr> g_loading;
ui::ImagePtr g_background;
MenuPainter g_painter;
SDL_Window* g_window = nullptr;  // while the menu is open
struct Picture {
    std::shared_future<ui::ImagePtr> image;
    bool missed = false;  // the page was filled without it
};
std::map<std::string, Picture> g_pictures;
// A save state, as its files were when they were looked at. The menu draws what was read last
struct Seen {
    states::Slot slot;
    SDL_Time changed = 0, picture_changed = 0;
};
using Slots = std::vector<Seen>;  // from 1 on
Slots g_slots;
Apart<Slots> g_slots_read;
std::deque<std::function<void()>> g_pending;  // each asks something as soon as it can, one after the other
Wish g_wish = Wish::None;
std::string g_language_before;  // when the menu was opened
bool g_wanted = false, g_leaving = false, g_mouse_down = false, g_same_page = true, g_lost_shown = false;
std::pair<bool, bool> g_shape;  // of the window, as the rows show it
Uint64 g_drawn = 0, g_start = 0, g_repeat_at = 0, g_refill_at = 0, g_saving = 0;
ui::Input g_repeat{};
SDL_JoystickID g_axis_of = 0;
int g_axis = 0, g_tab = 0, g_saving_slot = 0;
unsigned g_result = 0;
uint32_t g_not_kept = 0;
std::optional<uint64_t> g_place;  // while the place is saved for a restart: which state it had before
Apart<uint64_t> g_place_read;

std::string slot_name(int slot) {
    return slot == states::kBeforeSlot ? text("opt_before_slot") : slot == states::kQuickSlot ? text("opt_quick_slot") : slot == states::kLastSlot ? text("opt_last_slot") : slot > states::kSlots ? text("opt_auto_slot", {std::to_string(slot - states::kSlots)}) : text("opt_slot", {std::to_string(slot)});
}

std::string result_text(const states::Last& r) {
    static constexpr const char* kNames[] = {"", "state_saved", "state_loaded", "state_no_memory", "state_not_saved", "state_not_written", "state_not_loaded", "why_no_memory", "why_busy", "why_not_written"};
    const std::string words = text(kNames[(int)r.result], {slot_name(r.slot)});
    return r.result < states::Result::UnkeptNoMemory ? words : text("state_not_kept", {words});
}

SDL_Time changed(const std::string& file) {
    SDL_PathInfo info{};
    return SDL_GetPathInfo(file.c_str(), &info) ? info.modify_time : 0;
}

Slots read_slots() {
    Slots all;
    for (int n = 1; n <= states::kAllSlots; n++) {
        Seen s{states::slot(n)};
        if (s.slot.used) s.changed = changed(s.slot.picture.substr(0, s.slot.picture.find_last_of('.')) + ".state"), s.picture_changed = changed(s.slot.picture);
        all.push_back(std::move(s));
    }
    return all;
}

void show_slots(Slots all) {
    g_slots_read.drop();
    g_slots = std::move(all);
    refill();
}

void open_states(std::vector<Row> (*page)()) {
    files_menu::look([page] {
        return [page, all = read_slots()] {
            show_slots(all);
            g_view.open(page);
        };
    });
}

ui::ImagePtr slot_picture(const Seen& s) {
    const std::string& file = s.slot.picture;
    if (!s.picture_changed) return nullptr;
    const std::string key = file + "@" + std::to_string(s.picture_changed);
    auto it = g_pictures.find(key);
    if (it == g_pictures.end()) {
        std::erase_if(g_pictures, [&](const auto& p) { return p.first.starts_with(file + "@"); });
        it = g_pictures.emplace(key, Picture{on_thread([file] { return ui::picture_file(file, kPictureWidth); }).share()}).first;
    }
    if (ready(it->second.image)) return it->second.image.get();
    it->second.missed = true;
    return nullptr;
}

void watch_pictures() {
    bool came = false;
    for (auto& [key, p] : g_pictures)
        if (p.missed && ready(p.image)) p.missed = false, came = true;
    if (came) refill();
}

void save_state(int n) {
    g_saving = SDL_GetTicks();
    g_saving_slot = n;
    ask_titled(slot_name(n), text("state_saving"), {{text("opt_back"), Button::Cancel}}, [](int) { g_saving = 0; });
    states::save(n);
}

std::string about_state(const Seen& seen) {
    const states::Slot& s = seen.slot;
    if (s.compatible) return date(SDL_SECONDS_TO_NS((SDL_Time)s.created)) + (s.place.empty() ? "" : " · " + s.place);
    return s.used ? text("opt_slot_incompatible", {date(seen.changed)}) : text("opt_slot_empty");
}

Row slot(int n, const Seen& seen) {
    const states::Slot& s = seen.slot;
    return {.kind = Row::Slot, .label = slot_name(n), .hint = about_state(seen), .values = {text("opt_slot_save"), text("opt_slot_load")},
            .act = [n, used = s.used](int load) {
                if (load) {
                    states::load(n);
                    g_leaving = true;
                } else if (!used) save_state(n);
                else ask_titled(slot_name(n), text("state_overwrite", {std::to_string(n)}), {{text("opt_cancel"), Button::Cancel}, {text("opt_slot_save"), Button::Main}}, [n](int i) {
                    if (i == 1) save_state(n);
                });
            },
            .picture = s.used ? slot_picture(seen) : nullptr, .first = n <= states::kSlots, .second = s.compatible};
}

std::vector<Row> delete_states() {
    std::vector<Row> rows = {title("opt_delete_state")};
    for (int n = 1; n <= (int)g_slots.size(); n++) {
        const Seen& s = g_slots[(size_t)n - 1];
        if (!s.slot.used) continue;
        rows.push_back({.kind = Row::Delete, .label = slot_name(n), .hint = about_state(s), .values = {text("delete_save_go")}, .act = [n, words = slot_name(n) + "\n" + about_state(s)](int) {
            sure("delete_state_title", words + "\n\n" + text("delete_state_text"), "delete_save_go", [n] {
                files_menu::work("folder_deleting", [n]() -> Errands::Outcome {
                    const bool gone = states::remove(n);
                    return {.now = [all = read_slots()] { show_slots(all); }, .say = gone ? Errands::Then() : [] { tell_now(text("delete_state_failed")); }};
                });
            });
        }});
    }
    if (rows.size() == 1) rows.push_back({.kind = Row::Note, .label = text("opt_slot_empty")});
    return rows;
}

std::vector<Row> states_page() {
    std::vector<Row> rows = {title("opt_page_states")};
    bool any = false;
    for (int n = 1; n <= (int)g_slots.size(); n++) {
        const Seen& s = g_slots[(size_t)n - 1];
        any |= s.slot.used;
        if (n <= states::kSlots || s.slot.used) rows.push_back(slot(n, s));
    }
    if (any) rows.push_back({.kind = Row::Open, .label = text("opt_delete_state"), .act = [](int) { open_states(delete_states); }});
    return rows;
}

void reset_page(const ui::Rows& page) {
    const std::vector<Row> rows = page();
    for (const Row& r : rows)
        if (r.changed()) r.act(r.usual);
    g_view.refill();
}

void ask_reset(const ui::Rows& page) {
    std::string names;
    for (const Row& r : page())
        if (r.changed()) names += "\n" + r.label;
    if (names.empty()) return tell_now(text("reset_page_none"), "opt_reset_page");
    sure("reset_page_title", text("reset_page_text") + "\n" + names, "reset_settings_go", [page] { reset_page(page); });
}

struct Order {
    std::function<bool()> give;
    std::function<void()> take_back;
};

Row restarting(const char* label, const char* hint, const char* go, const char* head, const char* words, const char* yes, std::function<Order()> order) {
    return {.kind = Row::Delete, .label = text(label), .hint = text(hint), .values = {text(go)}, .act = [=](int) {
                sure(head, text(words), yes, [order] {
                    files_menu::work("files_reading", [order]() -> Errands::Outcome {
                        const Order o = order();
                        const bool given = o.give();
                        if (given && !files_menu::stopped()) return {.now = nullptr, .say = [] { want(Wish::Restart); }, .restarts = true};
                        o.take_back();
                        return {.now = nullptr, .say = files_menu::stopped() ? Errands::Then() : [] { tell_now(text("folder_not_saved")); }};
                    }, true);
                });
            }};
}

Order at_next_start(const char* option) {
    return {[option] { return options::set(option, 1); }, [option] { options::set(option, 0); }};
}

Row to_title() {
    return {.kind = Row::Open, .label = text("opt_title"), .hint = text("opt_title_hint"), .act = [](int) {
                sure("opt_title", text("restart_text"), "opt_title_go", [] {
                    scenes::to_title();
                    g_leaving = true;
                });
            }, .enabled = (scenes::state() & scenes::kInRoom) != 0};
}

// The game itself begins it, in a file that holds no save.
Row new_game() {
    return {.kind = Row::Open, .label = text("opt_new_game"), .hint = text("opt_new_game_hint"), .act = [](int) {
                files_menu::look([] {
                    return [free = backup::free_file()] {
                        if (!free) return tell_now(text("new_game_none"), "opt_new_game");
                        sure("opt_new_game", text("new_game_free", {std::to_string(free)}) + "\n\n" + text("restart_text"), "opt_title_go", [] {
                            scenes::to_title();
                            g_leaving = true;
                        });
                    };
                });
            }, .enabled = (scenes::state() & scenes::kInRoom) != 0};
}

std::vector<Row> saves() {
    std::vector<Row> rows = {heading("opt_group_saving"), {.kind = Row::Open, .label = text("opt_page_states"), .act = [](int) { open_states(states_page); }}, choice("opt_auto_state", "opt_auto_state_hint", "auto_state", kMinutes, ui::text_list("auto_state_modes"), 0),
                             toggle("opt_leave_state", "opt_leave_state_hint", "leave_state", false)};
    for (Row& r : files_menu::rows()) rows.push_back(std::move(r));
    rows.insert(std::ranges::find(rows, text("opt_export"), &Row::label), {to_title(), new_game()});
    rows.push_back(heading("opt_group_delete"));
    rows.push_back(restarting("opt_delete_save", "opt_delete_save_hint", "delete_save_go", "delete_save_title", "delete_save_text", "delete_save_go", [] {
        const auto all = std::make_shared<folders::Places>(places::all());
        return Order{[all] { return all->order(folders::Kind::Save, files_menu::stopped); }, [all] { all->take_back(); }};
    }));
    return rows;
}

std::vector<Row> advanced() {
    std::vector<Row> rows = {title("opt_page_advanced")};
    if (gfx::vsync_matters()) {
        Row vsync = toggle("opt_vsync", gfx::vsync_off_tears() ? "pc_vsync_off_hint" : "opt_vsync_hint", "vsync", gfx::vsync_usual());
        vsync.act = [](int on) { options::set("vsync", (on != 0) == gfx::vsync_usual() ? "" : std::to_string(on)); };  // the usual again: it may change with the frame rate
        if (lossless::running()) vsync.at = 1, vsync.enabled = false, vsync.hint = text("pc_vsync_generated_hint");  // each picture has its time then
        rows.push_back(std::move(vsync));
    }
    rows.push_back(toggle("opt_record_thread", "opt_record_thread_hint", "record_thread", true));
    rows.push_back(toggle("opt_detailed_log", "opt_detailed_log_hint", "detailed_log", false));
    rows.push_back(heading("opt_group_delete"));
    rows.push_back(restarting("opt_shaders", "opt_shaders_hint", "delete_save_go", "opt_shaders", "clear_shaders_text", "clear_shaders_restart", [] { return at_next_start("forget_shaders"); }));
    return rows;
}

std::vector<Row> quality() {
    static constexpr int kSteps[] = {0, 1, 2};
    static constexpr int kTwo[] = {0, 1};
    const std::vector<std::string> strengths = {text("opt_off"), text("look_light"), text("look_strong")};
    return {title("opt_page_quality"), choice("opt_edge_smoothing", "opt_edge_smoothing_hint", "smaa", kTwo, {text("opt_off"), "SMAA"}, 0),
            choice("opt_paper_shadows", "opt_paper_shadows_hint", "paper_shadows", kSteps, strengths, 0), choice("opt_old_tv", "opt_old_tv_hint", "old_tv", kSteps, strengths, 0)};
}

std::vector<Row> looks() {
    static constexpr int kWeak[] = {0, 1, 2, 3};
    static constexpr int kSharp[] = {0, 25, 50, 75, 100};
    static constexpr int kSaturations[] = {0, 25, 50, 75, 90, 100, 110, 125, 150, 175, 200};
    static constexpr int kAround[] = {70, 75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 125, 130};
    const auto percent = [](std::span<const int> values) {
        std::vector<std::string> names;
        for (const int v : values) names.push_back(std::to_string(v) + "%");
        return names;
    };
    std::vector<std::string> sharp = percent(kSharp);
    sharp[0] = text("opt_off");
    return {title("opt_page_looks"), choice("opt_sharpening", "opt_sharpening_hint", "sharpening", kSharp, sharp, 0), choice("opt_saturation", "opt_saturation_hint", "saturation", kSaturations, percent(kSaturations), 100),
            choice("opt_brightness", "opt_brightness_hint", "brightness", kAround, percent(kAround), 100), choice("opt_contrast", "opt_contrast_hint", "contrast", kAround, percent(kAround), 100),
            choice("opt_gamma", "opt_gamma_hint", "gamma", kAround, percent(kAround), 100),
            choice("opt_colours_apart", "opt_colours_apart_hint", "colours_apart", kWeak, {text("opt_off"), text("weak_red"), text("weak_green"), text("weak_blue")}, 0)};
}

std::vector<Row> resolution() {
    static constexpr int kTwo[] = {0, 1};
    std::vector<std::string> names;
    for (const int n : kLines) names.push_back(resolution_name(n));
    Row dynamic = toggle("opt_dyn_res", "opt_dyn_res_hint", "dyn_res", false);
    if (!gfx::dynamic_resolution_possible()) dynamic.hint = text("opt_dyn_res_none"), dynamic.at = 0, dynamic.enabled = false;
    return {title("opt_page_res"), choice("opt_resolution", "opt_resolution_hint", "res_lines", kLines, names, 0), dynamic,
            choice("opt_enlarging", "opt_enlarging_hint", "fsr", kTwo, {text("opt_enlarging_usual"), "FSR 1"}, 0)};
}

std::vector<Row> graphics() {
    g_shape = {windows::fullscreen(), windows::other_shape()};
    Row res = page("opt_page_res", text("opt_page_res_hint"), resolution);
    res.values = {resolution_name(options::number("res_lines", 0))};
    std::vector<Row> rows = {heading("opt_group_picture")};
    // not in safe mode: it would switch the player's own picture settings on
    if (!options::is_plain()) rows.insert(rows.end(), {best_menu::row(), best_menu::hint_row()});
    rows.push_back(res);
    if (g_shape.second) {
        static constexpr int kModes[] = {0, 3, 1, 2};  // as gfx::set_tv_aspect() has them
        const std::vector<std::string> modes = ui::text_list("aspect_modes");
        rows.push_back({.kind = Row::Choice, .label = text("opt_aspect"), .hint = text("opt_aspect_hint"), .values = modes, .at = (int)(std::ranges::find(kModes, std::clamp(options::number("tv_aspect", 0), 0, 3)) - kModes),
                        .act = [](int i) { options::set("tv_aspect", kModes[i]); }, .usual = 0});
    }
    if (const auto rate = lossless::rate_row()) rows.push_back(*rate);
    rows.push_back(lossless::row());
    rows.push_back(page("opt_page_quality", text("opt_page_quality_hint"), quality));
    rows.push_back(page("opt_page_looks", text("opt_page_looks_hint"), looks));
    rows.push_back(performance::row());
    rows.push_back(heading("opt_page_screen"));
    rows.push_back({.kind = Row::Toggle, .label = text("pc_fullscreen"), .hint = fullscreen_key(), .values = on_off(), .at = g_shape.first, .act = [](int on) { windows::set_fullscreen(on); }, .usual = 0});
    rows.push_back(toggle("pc_match_display", "pc_match_display_hint", "match_display", false));
    rows.push_back(heading("opt_group_more"));
    rows.push_back(page("opt_page_advanced", text(gfx::vsync_matters() ? "opt_page_advanced_hint" : "opt_page_advanced_hint_no_vsync"), advanced));
    return rows;
}

Row volume(const std::string& name) {
    const int at = std::clamp(options::number(name, 100), 0, 100);
    return {.kind = Row::Slider, .label = text("opt_" + name), .hint = text("opt_" + name + "_hint"), .values = {text("opt_volume_percent", {std::to_string(at)})}, .at = at, .act = [name](int to) { options::set(name, to); }, .usual = 100};
}

Row language() {
    Row row{.kind = Row::Choice, .label = text("opt_language"), .hint = text("opt_language_hint"), .act = [](int i) {
        if (can_write(kLanguages[i].code, kLanguages[i].name)) options::set("language", kLanguages[i].code);
        else tell_now(text("language_no_font"), "opt_language");
    }};
    const std::string now = options::word("language", config::language);
    for (const auto& l : kLanguages) {
        if (now == l.code) row.at = (int)row.values.size();
        row.values.push_back(l.name);
    }
    return row;
}

int text_size() { return std::clamp(options::number("text_size", kUsualTextSize), 0, (int)std::size(kTextSizes) - 1); }

void ask_unsaved() {
    ask("opt_restart", text("place_not_saved") + "\n\n" + text("restart_text"), {{text("opt_cancel"), Button::Cancel}, {text("res_restart_now"), Button::Main}}, [](int i) {
        if (i == 1) want(Wish::Restart);
        else last_session::stay();
    });
}

uint64_t last_place() { return states::slot(states::kLastSlot).order; }

void restart_from_here() {
    if (!options::in_use("leave_state", 0)) return want(Wish::Restart);
    files_menu::look([] {
        return [before = last_place()] {
            ask_titled(text("opt_restart"), text("quit_saving"), {{text("opt_cancel"), Button::Cancel}}, [](int) {
                g_place.reset();
                g_place_read.drop();
                last_session::stay();
            });
            g_place = before;
            windows::keep_answering(last_session::leave);
        };
    });
}

void watch_place() {
    if (!g_place || states::working()) return;
    if (!g_place_read.waits()) g_place_read.ask(last_place);
    uint64_t now = 0;
    if (!g_place_read.done(now)) return;
    const uint64_t before = *std::exchange(g_place, std::nullopt);
    now != before ? want(Wish::Restart) : ask_unsaved();
}

Row safe_mode() {
    const bool on = options::is_plain();
    return {.kind = Row::Open, .label = text(on ? "opt_normal_restart" : "opt_safe_restart"), .hint = text(on ? "opt_normal_restart_hint" : "opt_safe_restart_hint"), .act = [on](int) {
                ask(on ? "opt_normal_restart" : "crash_safe_mode", text(on ? "opt_normal_restart_hint" : "opt_safe_restart_hint") + "\n\n" + text("restart_text"),
                    {{text("opt_cancel"), Button::Cancel}, {text("res_restart_now"), Button::Main}}, [on](int i) {
                        if (i != 1) return;
                        if (!on && !options::set("safe_start", 1)) return tell_now(text("folder_not_saved"));
                        want(Wish::Restart);
                    });
            }};
}

std::vector<Row> sound() {
    std::vector<std::string> boosts = {text("opt_off")};
    for (int i = 1; i <= kBoosts; i++) boosts.push_back(text("opt_audio_boost_db", {std::to_string(i)}));
    return {
        heading("opt_group_volume"), volume("volume"), volume("music_volume"), volume("effects_volume"),
        {.kind = Row::Choice, .label = text("opt_audio_boost"), .hint = text("opt_audio_boost_hint"), .values = boosts, .at = std::clamp(options::number("audio_boost_db", 0), 0, kBoosts),
         .act = [](int i) { options::set("audio_boost_db", i); }, .wrap = false, .usual = 0},
        heading("opt_group_speakers"), toggle("opt_mono", "opt_mono_hint", "mono", false),
    };
}

std::vector<Row> game() {
    std::vector<std::string> sizes;
    for (const int s : kTextSizes) sizes.push_back(text("opt_volume_percent", {std::to_string(s)}));
    std::vector<Row> rows = {
        heading("opt_group_text"), language(),
        {.kind = Row::Choice, .label = text("opt_text_size"), .hint = text("opt_text_size_hint"), .values = sizes, .at = text_size(), .act = [](int i) {
             options::set("text_size", i);
             g_view.text_scale = (float)kTextSizes[i] / 100;
             g_view.refill();
         }, .usual = kUsualTextSize},
    };
    rows.push_back(heading("opt_group_files"));
    rows.push_back({.kind = Row::Note, .label = text("game_in_use", {game_version()})});
    rows.push_back({.kind = Row::Open, .label = text("opt_check_game"), .hint = text("opt_check_game_hint"), .act = [](int) { file_check::start(g_file); }});
    // The launcher gives its own copy of the game at every start.
    if (!places::by_launcher()) {
        rows.push_back({.kind = Row::Open, .label = text("opt_other_game"), .hint = text("opt_other_game_hint"), .act = [](int) {
            sure("opt_other_game", text("other_game_text"), "res_restart_now", [] {
                if (!options::set("game", "")) return tell_now(text("folder_not_saved"));
                g_wish = Wish::Restart;
            });
        }});
    }
    rows.push_back(folders_menu::row());
    for (Row& r : update_menu::rows()) rows.push_back(std::move(r));
    rows.push_back(heading("opt_group_trouble"));
    if (options::is_plain()) rows.push_back(safe_mode());
    else rows.push_back({.kind = Row::Open, .label = text("opt_restart"), .hint = text("opt_restart_hint"), .act = [](int) {
        ask("opt_restart", text("opt_restart_hint") + (options::in_use("leave_state", 0) ? "" : "\n\n" + text("restart_text")),
            {{text("opt_cancel"), Button::Cancel}, {text("res_restart_now"), Button::Main}}, [](int i) {
                if (i == 1) restart_from_here();
            });
    }});
    if (!options::is_plain()) rows.push_back(safe_mode());
    rows.push_back(restarting("opt_reset_settings", "opt_reset_settings_hint", "reset_settings_go", "reset_settings_title", "reset_settings_text", "reset_settings_go", [] { return at_next_start("reset_settings"); }));
    if (!places::by_launcher()) {
        rows.push_back(heading("opt_group_delete"));
        rows.push_back(restarting("opt_remove_game", "opt_remove_game_hint", "remove_game_go", "remove_game_title", "remove_game_text", "remove_game_go", [] {
            const auto all = std::make_shared<folders::Places>(places::all());
            return Order{[all] { return all->order(folders::Kind::States, files_menu::stopped) && options::set("remove_game", 1) && options::set("game", ""); },
                         [all, game = options::word("game")] { options::set("remove_game", 0), options::set("game", game), all->take_back(); }};
        }));
    }
    return rows;
}

std::vector<Row> items_page() {
    std::vector<Row> rows = {title("opt_give_item")};
    const std::vector<mods::Item> all = mods::items();
    for (const mods::Item& i : all)
        rows.push_back({.kind = Row::Open, .label = i.name, .hint = i.held ? text("give_item_held", {std::to_string(i.held)}) : "", .act = [number = i.number](int) {
            if (!::mods::give_item(number)) tell_now(text("give_item_full"));
            g_view.refill();
        }});
    if (all.empty()) rows.push_back({.kind = Row::Note, .label = text("give_item_no_game")});
    return rows;
}

std::vector<Row> challenges_page() { return {title("opt_group_challenge"), toggle("opt_hard", "opt_hard_hint", "hard", false), toggle("opt_other_enemies", "opt_other_enemies_hint", "other_enemies", false)}; }

std::vector<Row> cheats_page() {
    Row cheats = toggle("opt_cheats", nullptr, "cheats", false);
    cheats.act = [](int on) {
        options::set("cheats", on);
        g_view.refill();
    };
    std::vector<Row> rows = {title("opt_group_cheats"), {.kind = Row::Note, .label = text("cheats_backup")}, cheats};
    if (!options::number("cheats", 0)) return rows;
    const std::vector<std::string> times = {text("opt_off"), "×2", "×5", "×10"};
    for (Row r : {toggle("opt_cheat_strike", "opt_cheat_strike_hint", "cheat_strike", false),
                  toggle("opt_cheat_hits", "opt_cheat_hits_hint", "cheat_hits", false),
                  toggle("opt_cheat_stylish", "opt_cheat_stylish_hint", "cheat_stylish", false),
                  choice("opt_cheat_xp", "opt_cheat_xp_hint", "cheat_xp", kTimes, times, 1),
                  toggle("opt_cheat_hp", "opt_cheat_hp_hint", "cheat_hp", false),
                  toggle("opt_cheat_heal", "opt_cheat_heal_hint", "cheat_heal", false),
                  toggle("opt_cheat_status", "opt_cheat_status_hint", "cheat_status", false),
                  toggle("opt_cheat_keep", "opt_cheat_keep_hint", "cheat_keep", false),
                  toggle("opt_cheat_missed", "opt_cheat_missed_hint", "cheat_missed", false),
                  toggle("opt_cheat_shop", "opt_cheat_shop_hint", "cheat_shop", false),
                  toggle("opt_cheat_coins", "opt_cheat_coins_hint", "cheat_coins", false),
                  choice("opt_cheat_pickup", "opt_cheat_pickup_hint", "cheat_pickup", kTimes, times, 1),
                  toggle("opt_cheat_tokens", "opt_cheat_tokens_hint", "cheat_tokens", false),
                  toggle("opt_cheat_flip", "opt_cheat_flip_hint", "cheat_flip", false),
                  choice("opt_cheat_speed", "opt_cheat_speed_hint", "cheat_speed", kSpeeds, {text("opt_off"), "×1.5", "×2"}, 100),
                  toggle("opt_cheat_moon", "opt_cheat_moon_hint", "cheat_moon", false),
                  toggle("opt_cheat_clock", "opt_cheat_clock_hint", "cheat_clock", false),
                  toggle("opt_cheat_pit_key", "opt_cheat_pit_key_hint", "cheat_pit_key", false),
                  toggle("opt_cheat_light", "opt_cheat_light_hint", "cheat_light", false)}) {
        r.indent = true;
        rows.push_back(std::move(r));
    }
    const std::pair<const char*, mods::Gift> gifts[] = {{"opt_give_cards", mods::kCards}, {"opt_give_maps", mods::kMaps}, {"opt_give_strength", mods::kStrength},
                                                        {"opt_give_characters", mods::kCharacters}, {"opt_give_pixls", mods::kPixls}};
    for (const auto& [name, what] : gifts)
        rows.push_back({.kind = Row::Open, .label = text(name), .hint = text((std::string(name) + "_hint").c_str()), .act = [name, what](int) {
            if (!(scenes::state() & scenes::kInRoom)) return tell_now(text("give_item_no_game"));
            sure(name, text("give_text"), "give_go", [what] { ::mods::set_option("give", what); });
        }, .indent = true});
    Row item = page("opt_give_item", text("opt_give_item_hint"), items_page);
    item.indent = true;
    rows.push_back(std::move(item));
    return rows;
}

// A page of switches, which shows whether any of them is on.
Row switched_page(const char* label, ui::Rows rows, std::initializer_list<const char*> switches) {
    Row r = page(label, "", std::move(rows));
    r.values = {on_off()[std::ranges::any_of(switches, [](const char* s) { return options::number(s, 0) != 0; })]};
    return r;
}

void leave_menu(bool for_map) {
    const auto leave = [for_map] {
        g_leaving = true;
        if (for_map) map_view::open();
    };
    const std::string now = options::word("language", config::language);
    if (now == config::language || now == g_language_before) return leave();
    ask("opt_language", text("language_restart"), {{text("opt_later"), Button::Normal}, {text("res_restart_now"), Button::Main}}, [leave](int i) {
        if (i == 1) g_wish = Wish::Restart;
        else leave();
    });
}

std::vector<Row> mods() {
    return {heading("opt_group_modifiers"), switched_page("opt_group_challenge", challenges_page, {"hard", "other_enemies"}), switched_page("opt_group_cheats", cheats_page, {"cheats"}),
            heading("opt_group_playing"),
            {.kind = Row::Open, .label = text("opt_open_map"), .act = [](int) { leave_menu(true); }, .enabled = options::in_use("level_map", 1) != 0},
            toggle("page_level_map", "opt_level_map_hint", "level_map", true),
            toggle("opt_page_boss_hp", "opt_page_boss_hp_hint", "page_boss_hp", false),
            choice("opt_page_spoilers", "opt_page_spoilers_hint", "page_spoilers", {0, 1, 2}, ui::text_list("page_spoilers"), 0),
            toggle("opt_free_walk", "opt_free_walk_hint", "free_walk", false),
            toggle("opt_health_bars", "opt_health_bars_hint", "health_bars", false),
            toggle("opt_hud_away", "opt_hud_away_hint", "hud_away", false),
            toggle("opt_no_warning", "opt_no_warning_hint", "no_warning", false),
            toggle("opt_sound_texts", "opt_sound_texts_hint", "sound_texts", false),
            heading("opt_group_speech"),
            toggle("opt_instant_text", "opt_instant_text_hint", "instant_text", false),
            toggle("opt_one_is_no", "opt_one_is_no_hint", "one_is_no", false),
            toggle("opt_talk_on", "opt_talk_on_hint", "talk_on", false),
            heading("opt_group_start"),
            toggle("opt_skip_fade", "opt_skip_fade_hint", "skip_fade", true),
            toggle("opt_intro_skip", "opt_intro_skip_hint", "intro_skip", false),
            heading("opt_group_picture"),
            toggle("opt_redrawn", "opt_redrawn_hint", "redrawn", true)};
}

void pause(bool on) {
    live::pause(on);
    audio::set_paused(on);
    performance::restart();
}

void show(bool bare) {
    g_window = windows::lend();
    g_language_before = options::word("language", config::language);
    pause(true);
    controls::hold(true);
    if (g_loading.valid()) g_background = g_loading.get();
    g_view.tabs = {{text("opt_saves"), with_reset(saves)}, {text("opt_graphics"), with_reset(graphics)}, {text("opt_group_sound"), with_reset(sound)}, {text("opt_controls"), with_reset(controls_menu::rows)}, {text("opt_game"), with_reset(game)}, {text("opt_mods"), with_reset(mods)}};
    g_view.quit = text("opt_quit");
    g_view.back = text("opt_back");
    g_view.on_close = [] { leave_menu(false); };
    g_view.on_sound = menu_audio::play;
    g_view.on_quit = [] { sure("opt_quit", text("quit_confirm"), "opt_quit", [] { g_wish = Wish::Quit; }); };
    g_view.on_info = [] { g_view.ask(about(), nullptr); };
    g_view.music_on = menu_audio::menu_music_on();
    if (menu_audio::has_music(*g_disc)) g_view.on_music = [] {
        menu_audio::toggle_menu_music();
        g_view.music_on = menu_audio::menu_music_on();
    };
    g_view.text_scale = (float)kTextSizes[text_size()] / 100;
    g_view.bare = bare;
    if (!bare) g_view.set_background(g_background, std::make_unique<art::Scene>(art::Studio::open(g_disc, config::cache_dir + "/pages", art::Studio::For::Menu, g_larger)));
    g_view.start(g_tab);
    g_start = SDL_GetTicks();
    g_axis = 0;
    g_repeat_at = g_refill_at = 0;
    g_leaving = g_mouse_down = false;
    if (bare) return;
    menu_audio::play(ui::Sound::Open);
    menu_audio::music(true);
}

void draw() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(g_window, &w, &h);
    if (w <= 0 || h <= 0) return;
    auto page = std::make_shared<ui::Canvas>();
    page->begin((float)w, (float)h);
    g_view.draw(*page, (float)(SDL_GetTicks() - g_start) / 1000);
    g_painter.show(std::move(page));
}

void handle(ui::Input key) {
    const size_t depth = g_view.depth();
    const bool asking = g_view.asking();
    g_view.input(key);
    g_same_page = g_view.depth() == depth && g_view.asking() == asking && !g_view.unseen();
}

void press(ui::Input key, bool repeats) {
    handle(key);
    g_repeat = key;
    g_repeat_at = repeats && g_same_page ? SDL_GetTicks() + kRepeatAfter : 0;
}

// What a key does here: those of every program, and those that the player chose for the game.
std::optional<ui::Input> way(SDL_Scancode key) {
    using ui::Input;
    switch (key) {
    case SDL_SCANCODE_PAGEUP: return Input::PreviousTab;
    case SDL_SCANCODE_PAGEDOWN: return Input::NextTab;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return Input::Ok;
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_BACKSPACE: return Input::Back;
    case SDL_SCANCODE_LEFT: return Input::Left;
    case SDL_SCANCODE_RIGHT: return Input::Right;
    case SDL_SCANCODE_UP: return Input::Up;
    case SDL_SCANCODE_DOWN: return Input::Down;
    default: break;
    }
    switch (controls::function_of_key(key)) {
    case pad_map::kJump: return Input::Ok;
    case pad_map::kPixl: return Input::Back;
    case pad_map::kLeft: return Input::Left;
    case pad_map::kRight: return Input::Right;
    case pad_map::kUp: return Input::Up;
    case pad_map::kDown: return Input::Down;
    default: return std::nullopt;
    }
}

void pad_button(const SDL_GamepadButtonEvent& e) {
    using ui::Input;
    switch (e.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return press(Input::Left, true);
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return press(Input::Right, true);
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return press(Input::Up, true);
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return press(Input::Down, true);
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return press(Input::PreviousTab, false);
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return press(Input::NextTab, false);
    default: break;
    }
    const pad_map::MenuButtons on = controls::in_menu(e.which);
    if (e.button == on.select) return press(Input::Ok, false);
    if (e.button == on.back) return press(Input::Back, false);
    const int function = controls::map_of(e.which).function(e.button);
    const bool closes = e.button == SDL_GAMEPAD_BUTTON_GUIDE || e.button == SDL_GAMEPAD_BUTTON_START || e.button == SDL_GAMEPAD_BUTTON_BACK || function == pad_map::kOptions || function == pad_map::kOptionsToo;
    if (closes && !g_view.asking()) leave_menu(false);
}

void pad_stick(const SDL_GamepadAxisEvent& e) {
    if (e.axis != SDL_GAMEPAD_AXIS_LEFTX && e.axis != SDL_GAMEPAD_AXIS_LEFTY) return;
    if (controls_menu::sticks_shown()) {
        if (std::exchange(g_axis, 0)) g_repeat_at = 0;
        return;
    }
    if (g_axis && g_axis_of != e.which && controls::about(g_axis_of).id) return;
    const int side = e.axis == SDL_GAMEPAD_AXIS_LEFTX ? 1 : 2;
    if (abs(e.value) < kRest && g_axis == side) {
        g_axis = 0;
        g_repeat_at = 0;
    } else if (abs(e.value) > kStick && (!g_axis || g_axis_of != e.which)) {
        g_axis = side;
        g_axis_of = e.which;
        press(side == 1 ? (e.value > 0 ? ui::Input::Right : ui::Input::Left) : e.value > 0 ? ui::Input::Down : ui::Input::Up, true);
    }
}

void load_unkept(const states::Last& r) {
    ask("act_load_state", result_text(r), {{text("opt_cancel"), Button::Cancel}, {text("load_anyway"), Button::Normal}}, [slot = r.slot](int i) {
        if (i != 1) return;
        states::load(slot, false);
        g_leaving = true;
    });
}

void watch_results() {
    states::Last r = states::last_result();
    const bool replaces = g_saving || !g_view.asking();
    const auto say = [&](std::function<void()> dialog) { is_open() && replaces ? dialog() : open_with(std::move(dialog)); };
    if (g_saving) {
        const Uint64 passed = SDL_GetTicks() - g_saving;
        const bool done = r.number != g_result && r.slot == g_saving_slot;
        if (passed < (done ? kSavingLeast : kSavingMost)) return;
        if (!done) r = {states::Result::NotSaved, g_saving_slot, r.number};
        g_saving = 0;
        if (r.result == states::Result::Saved) ask_titled(slot_name(r.slot), result_text(r), {{text("opt_ok"), Button::Close}}, nullptr);
    } else if (r.number == g_result) return;
    g_result = r.number;
    if (r.result >= states::Result::UnkeptNoMemory) return say([r] { load_unkept(r); });
    if (r.slot == states::kQuickSlot && !is_open()) return overlay::say(result_text(r));
    if (r.result == states::Result::Loaded) return;
    if (r.result != states::Result::Saved) say([words = result_text(r)] { tell_now(words); });
    if (!is_open()) return;
    g_slots_read.ask(read_slots);
    g_refill_at = SDL_GetTicks() + kPictureLater;
}

void watch_saves() {
    const uint32_t now = console::nand::not_kept();
    if (std::exchange(g_not_kept, now) != now) tell(text("game_not_saved"));
}

void ask_next() {
    if (g_pending.empty()) return;
    const auto ask = std::move(g_pending.front());
    g_pending.pop_front();
    g_wanted = !g_pending.empty();
    ask();
}

}  // namespace

void prepare(game::Game& game, art::Larger larger) {
    lost_disc::use(game);
    g_disc = game.disc();
    g_file = game.source().path;
    g_version = game.version();
    g_larger = std::move(larger);
    menu_audio::prepare(g_disc);
    g_loading = std::async(std::launch::async, [] { return ui::jpeg("menu_background.jpg"); });
}

void open() { g_wanted = !is_open(); }

ui::Rows with_reset(ui::Rows page) {
    return [page = std::move(page)] {
        std::vector<Row> rows = page();
        if (std::ranges::none_of(rows, [](const Row& r) { return r.usual >= 0; })) return rows;
        const auto deletion = std::ranges::find_if(rows, [](const Row& r) { return r.kind == Row::Heading && r.label == text("opt_group_delete"); });
        rows.insert(deletion, {.kind = Row::Delete, .label = text("opt_reset_page"), .hint = text("opt_reset_page_hint"), .values = {text("reset_settings_go")}, .act = [page](int) { ask_reset(page); }});
        return rows;
    };
}

void open_with(std::function<void()> ask) {
    g_pending.push_back(std::move(ask));
    g_wanted = true;
}

void tell(const std::string& words) {
    open_with([words] { tell_now(words); });
}

std::string resolution_name(int lines) {
    const std::string name = std::to_string(lines) + "p";
    return lines == 0 ? text("res_auto") : lines == 480 ? text("res_original", {name}) : name;
}

bool is_open() { return g_window != nullptr; }

void want(Wish wish) { g_wish = wish; }

void refill() {
    if (is_open() && !g_view.bare) g_view.refill();
}

SDL_Window* window() { return g_window; }

std::string game_version() { return g_version.empty() ? "" : region(g_version) + " (" + g_version + ")"; }

void event(const SDL_Event& e) {
    if (controls_menu::event(e)) return;
    const auto point = [&](float x, float y, bool down) {
        const float density = SDL_GetWindowPixelDensity(g_window);
        g_view.pointer(x * density, y * density, down, std::exchange(g_mouse_down, down));
    };
    const SDL_WindowID own = SDL_GetWindowID(g_window);
    switch (e.type) {
    case SDL_EVENT_MOUSE_MOTION:
        if (e.motion.windowID == own) point(e.motion.x, e.motion.y, g_mouse_down);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.windowID == own && e.button.button == SDL_BUTTON_LEFT) point(e.button.x, e.button.y, e.button.down);
        break;
    case SDL_EVENT_DROP_FILE:
        if (!e.drop.data || g_view.asking()) break;
        files_menu::look([file = std::string(e.drop.data)] {
            return [file, far = places::out_of_reach(file)] { far ? tell_now(text("pc_out_of_reach", {file})) : lossless::dropped(file); };
        });
        break;
    case SDL_EVENT_MOUSE_WHEEL: g_view.wheel(e.wheel.y); break;
    case SDL_EVENT_KEY_DOWN:
        if ((e.key.mod & SDL_KMOD_ALT) || (e.key.repeat && !g_same_page)) break;
        if (const auto key = way(e.key.scancode); key && !(e.key.repeat && (key == ui::Input::Ok || key == ui::Input::Back))) handle(*key);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: pad_button(e.gbutton); break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP: g_repeat_at = 0; break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        g_axis = 0;
        g_repeat_at = 0;
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: pad_stick(e.gaxis); break;
    default: break;
    }
}

Wish tick() {
    watch_saves();
    if (!is_open()) {
        files_menu::tick();
        watch_results();
        if (lost_disc::wants() && windows::shown() && !states::waits_at_start()) {
            show(true);
            lost_disc::ask();
        } else if (g_wanted && windows::shown() && !states::waits_at_start()) {
            g_wanted = false;
            show(!g_pending.empty());
            ask_next();
        } else if (windows::shown() && !states::waits_at_start()) {
            if (button_names::Pad pad; controls::take_new(pad)) {
                show(true);
                controls_menu::offer(pad);
            } else if (const SDL_JoystickID id = controls::take_unknown()) {
                show(true);
                controls_menu::offer_lesson(id);
            } else if (controls::take_lost()) {
                show(true);
                tell_now(text("pad_lost_text"), "pad_lost_title");
                g_lost_shown = true;
            }
        }
        return g_wish;
    }
    if (g_lost_shown && controls::connected()) {
        g_lost_shown = false;
        g_view.dismiss();
    }
    const Uint64 now = SDL_GetTicks();
    if (g_repeat_at && now >= g_repeat_at) {
        handle(g_repeat);
        g_repeat_at = g_same_page ? now + kRepeatEvery : 0;
    }
    const bool unseen = g_view.unseen();
    watch_results();
    watch_place();
    controls_menu::tick();
    update_menu::tick();
    files_menu::tick();
    file_check::tick();
    lost_disc::tick();
    best_menu::tick();
    if (!g_leaving && !g_view.asking()) ask_next();
    const bool opened = !unseen && g_view.unseen();
    if (opened) {
        g_same_page = false;
        g_repeat_at = 0;
    }
    if (g_view.bare && !g_view.asking()) g_leaving = true;
    if (Slots all; g_slots_read.done(all)) show_slots(std::move(all));
    watch_pictures();
    if (g_shape != std::pair(windows::fullscreen(), windows::other_shape())) {
        g_shape = {windows::fullscreen(), windows::other_shape()};
        g_view.refill();
    }
    if (g_refill_at && now >= g_refill_at) {
        g_refill_at = 0;
        g_slots_read.ask(read_slots);
    }
    if (g_leaving) close();
    else if (g_wish == Wish::None && g_painter.taken() && now - g_drawn >= kFrame) {
        g_drawn = now;
        if (!(SDL_GetWindowFlags(g_window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN))) draw();
    }
    return g_wish;
}

int patience() {
    const Uint64 since = SDL_GetTicks() - g_drawn;
    return since < kFrame ? std::min(int(kFrame - since), kLook) : kLook;
}

void close(bool back_to_game) {
    if (!is_open()) return;
    if (!g_view.bare) g_tab = g_view.tab();
    g_leaving = g_lost_shown = false;
    g_saving = 0;
    g_place.reset();
    g_place_read.drop();
    g_slots_read.drop();
    controls_menu::reset();
    update_menu::reset();
    files_menu::reset();
    file_check::reset();
    best_menu::reset();
    g_window = nullptr;
    if (!g_view.bare) menu_audio::play(ui::Sound::Close);
    menu_audio::music(false);
    if (!back_to_game) return best_settings::stop();
    g_painter.show(nullptr);
    g_view.set_background(nullptr, nullptr);
    windows::take_back();
    controls::hold(false);
    pause(false);
}

}  // namespace desktop::menu
