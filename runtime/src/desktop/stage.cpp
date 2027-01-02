#include "stage.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <utility>
#include <vector>

#include "../build_info.h"
#include "../deep_thread.h"
#include "../platform.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "controls.h"
#include "menu_audio.h"
#include "options.h"

extern "C" const char superpaperflip_licenses[], superpaperflip_licenses_end[];

namespace desktop {
namespace {

constexpr Uint64 kPicture = SDL_NS_PER_SECOND / 60, kSlack = SDL_NS_PER_MS;
constexpr int kCovers = 4, kFrame = 16, kStick = 20000, kRest = 8000, kWheel = 3, kDrag = 10;
constexpr Uint64 kUnseen = 1000, kSeen = 1000;  // ms: a wait shorter than the first shows no page, and one that came stays for the second
constexpr Uint64 kRepeatAfter = 400, kRepeatEvery = 80;
constexpr float kFade = 400;
constexpr ui::Color kDim = 0x99203448;

void say(std::string words) {
    std::replace(words.begin(), words.end(), '\n', ' ');
    printf("%s\n", words.c_str());
    fflush(stdout);
}

std::vector<std::pair<SDL_JoystickID, SDL_Gamepad*>> g_opened;

void gone(SDL_JoystickID id) {
    std::erase_if(g_opened, [id](const auto& p) { return p.first == id && (SDL_CloseGamepad(p.second), true); });
}

}  // namespace

ui::Dialog about() {
    ui::Dialog d;
    d.title = ui::text("menu_about");
    d.text = "SuperPaperFlip " + std::string(build::version()) + " (" + build::commit() + ")\n\n" + std::string(superpaperflip_licenses, (size_t)(superpaperflip_licenses_end - superpaperflip_licenses));
    d.buttons = {{ui::text("opt_ok"), ui::Button::Close}};
    d.small = true;
    return d;
}

bool Stage::open(const windows::Options& o) {
    if (window_ || windowless_) return true;
    window_ = windows::make(o, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    renderer_ = window_ ? SDL_CreateRenderer(window_, nullptr) : nullptr;
    if (!renderer_) {
        close();
        return false;
    }
    place_ = o;
    if (o.fullscreen) SDL_SetWindowFullscreen(window_, true);
    SDL_SetRenderVSync(renderer_, 1);
    painter_ = std::make_unique<SdlPainter>(renderer_);
    return true;
}

void Stage::toggle_fullscreen() {
    const bool on = !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN);
    SDL_SetWindowFullscreen(window_, on);
    options::set("fullscreen", on);
}

void Stage::use(std::shared_ptr<disc::Partition> disc, art::Larger larger) {
    if (windowless_) return;
    coming_ = std::make_unique<art::Scene>(art::Studio::open(std::move(disc), config::cache_dir + "/pages", art::Studio::For::Pages, std::move(larger)));
}

void Stage::take_scene() {
    view_.set_scene(std::move(coming_));
    if (!visible_ || canvas_.width() <= 0) return;
    painter_->keep(canvas_);
    fades_ = SDL_GetTicks();
}

void Stage::close() {
    coming_ = nullptr;
    view_.set_scene(nullptr);
    painter_.reset();
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    renderer_ = nullptr;
    window_ = nullptr;
    visible_ = false;
}

void Stage::draw() {
    if (!window_) return;
    place_.follow(window_);
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return;
    page_.music = ui::SetupPage::None;
    if (disc_ && menu_audio::has_music(*disc_)) {
        page_.music = menu_audio::setup_music_on() ? ui::SetupPage::On : ui::SetupPage::Off;
        if (menu_audio::setup_music_on()) menu_audio::setup_music(disc_);
    }
    if (coming_ && coming_->ready()) take_scene();
    canvas_.begin((float)w, (float)h);
    view_.draw(canvas_, page_, seconds());
    if (dialog_) {
        canvas_.fill({0, 0, (float)w, (float)h}, kDim);
        over_.draw(canvas_, *dialog_, std::min((float)w / 832, (float)h / 468), seconds(), view_.dialog_box());
    }
    if (fades_) {
        const float left = 1 - (float)(SDL_GetTicks() - fades_) / kFade;
        painter_->cover(std::max(0.0f, left));
        if (left <= 0) fades_ = 0;
    }
    painter_->paint(canvas_);
    if (visible_) return;
    visible_ = true;
    SDL_ShowWindow(window_);
    for (int i = 0; i < kCovers; i++) {
        SDL_Delay(kFrame);
        painter_->paint(canvas_);
    }
}

// 60 pictures a second, also on a faster screen and where the driver does not wait for the screen.
void Stage::rest() {
    const Uint64 now = SDL_GetTicksNS();
    if (now + kSlack < next_) SDL_DelayNS(next_ - kSlack - now);
    next_ = now > next_ + kPicture ? now + kPicture : next_ + kPicture;
}

int Stage::event(const SDL_Event& e) {
    ui::Targets& on = dialog_ ? static_cast<ui::Targets&>(over_) : view_;
    const auto point = [&](float x, float y) {
        const float density = SDL_GetWindowPixelDensity(window_);
        const int i = on.at(x * density, y * density);
        return !dialog_ && i >= 0 && !view_.shows(x * density, y * density, i) ? -1 : i;
    };
    const auto move = [&](int dx, int dy) {
        const int was = std::exchange(on.focus, on.neighbour(on.focus, dx, dy));
        if (dialog_ && dy && on.focus == was) over_.scroll(kWheel * (float)dy);
        view_.reveal();
    };
    const auto hold = [&](int dx, int dy) {
        move(dx, dy);
        held_x_ = dx;
        held_y_ = dy;
        repeat_at_ = page_.list || dialog_ ? SDL_GetTicks() + kRepeatAfter : 0;
    };
    const auto press = [&] { return on.focus >= 0 ? on.focus : kNothing; };
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return kClosed;
    case SDL_EVENT_MOUSE_MOTION:
        if (!(e.motion.state & SDL_BUTTON_LMASK)) on.pressed = -1;
        if (!dialog_ && page_.list && on.pressed >= 0) {
            const float moved = drag_ - e.motion.y;
            if (!dragged_ && std::abs(moved) < kDrag) break;
            dragged_ = true;
            drag_ = e.motion.y;
            view_.drag(moved * SDL_GetWindowPixelDensity(window_));
            break;
        }
        if (const int i = point(e.motion.x, e.motion.y); i >= 0 && on.pressed < 0) on.focus = i;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        drag_ = e.button.y;
        dragged_ = false;
        if (e.button.button == SDL_BUTTON_LEFT && (on.pressed = point(e.button.x, e.button.y)) >= 0) on.focus = on.pressed;
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int was = on.pressed;
        if (e.button.button == SDL_BUTTON_LEFT) on.pressed = -1;
        if (e.button.button == SDL_BUTTON_LEFT && was >= 0 && !dragged_ && point(e.button.x, e.button.y) == was) return was;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (dialog_) over_.scroll(-kWheel * e.wheel.y);
        else view_.scroll(-e.wheel.y);
        break;
    case SDL_EVENT_KEY_DOWN:
        switch (e.key.key) {
        case SDLK_LEFT: move(-1, 0); break;
        case SDLK_RIGHT: move(1, 0); break;
        case SDLK_UP: move(0, -1); break;
        case SDLK_DOWN: move(0, 1); break;
        case SDLK_TAB:
            on.focus = on.next(on.focus, e.key.mod & SDL_KMOD_SHIFT ? -1 : 1);
            view_.reveal();
            break;
        case SDLK_ESCAPE:
            if (!e.key.repeat) return kBack;
            break;
        case SDLK_F11:
            if (!e.key.repeat) toggle_fullscreen();
            break;
        case SDLK_RETURN:
            if (e.key.mod & SDL_KMOD_ALT) {
                if (!e.key.repeat) toggle_fullscreen();
                break;
            }
            [[fallthrough]];
        case SDLK_KP_ENTER:
        case SDLK_SPACE:
            if (!e.key.repeat) return press();
            break;
        case SDLK_PAGEUP:
        case SDLK_PAGEDOWN:
            if (!e.key.repeat) menu_audio::setup_music_step(e.key.key == SDLK_PAGEDOWN);
            break;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (SDL_Gamepad* const pad = SDL_OpenGamepad(e.gdevice.which)) g_opened.push_back({e.gdevice.which, pad});
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTX && e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY) break;
        if (abs(e.gaxis.value) < kRest) {
            if (axis_ == e.gaxis.axis && axis_of_ == e.gaxis.which) axis_ = -1, repeat_at_ = 0;
        } else if (abs(e.gaxis.value) > kStick && axis_ < 0) {
            const int way = e.gaxis.value > 0 ? 1 : -1;
            axis_ = e.gaxis.axis;
            axis_of_ = e.gaxis.which;
            axis_ == SDL_GAMEPAD_AXIS_LEFTX ? hold(way, 0) : hold(0, way);
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        pad_ = e.gbutton.which;
        if (const pad_map::MenuButtons on = pad_buttons(); e.gbutton.button == on.select) return press();
        else if (e.gbutton.button == on.back) return kBack;
        switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: hold(-1, 0); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: hold(1, 0); break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: hold(0, -1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: hold(0, 1); break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: menu_audio::setup_music_step(false); break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: menu_audio::setup_music_step(true); break;
        case SDL_GAMEPAD_BUTTON_START: return press();
        case SDL_GAMEPAD_BUTTON_BACK: return kBack;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        gone(e.gdevice.which);
        if (axis_of_ == e.gdevice.which) axis_ = -1;
        [[fallthrough]];
    case SDL_EVENT_GAMEPAD_BUTTON_UP: repeat_at_ = 0; break;
    case SDL_EVENT_DROP_FILE:
        dropped_ = e.drop.data ? e.drop.data : "";
        return dropped_.empty() ? kNothing : kDropped;
    default: break;
    }
    return kNothing;
}

void Stage::turn_to(const ui::SetupPage& page) {
    const ui::SetupPage::Music music = page_.music;
    page_ = page;
    page_.music = music;
    std::string now = page.words;
    for (const ui::Button& b : page.buttons) now += "\n" + b.text;
    for (const ui::SetupPage::Line& l : page.lines) now += "\n" + l.text + l.place;
    if (now == shown_) return;
    shown_ = now;
    view_.pressed = -1;
    view_.focus = page.buttons.empty() || page.buttons[0].look == ui::Button::Red ? -1 : 0;
    for (size_t i = 0; i < page.buttons.size(); i++)
        if (page.buttons[i].look == ui::Button::Main) view_.focus = (int)i;
    if (!page.list) return;
    repeat_at_ = 0;
    if (!page.lines.empty()) view_.focus = (int)page.buttons.size() + std::clamp(page.line, 0, (int)page.lines.size() - 1);
    view_.top();
    view_.reveal();
}

void Stage::tell(ui::Dialog dialog) {
    dialog.within = true;
    over_.open(dialog);
    dialog_ = std::move(dialog);
    told_ = true;
}

void Stage::tell_info() {
    ui::Dialog d;
    d.text = page_.info + (page_.music == ui::SetupPage::None ? "" : "\n\n" + ui::text("song_keys"));
    d.buttons = {{ui::text("opt_ok"), ui::Button::Close}};
    tell(std::move(d));
}

int Stage::frame(const ui::SetupPage& page) {
    turn_to(page);
    int result = kNothing;
    if (!page_.list && !dialog_) repeat_at_ = 0;
    if (const Uint64 at = SDL_GetTicks(); repeat_at_ && at >= repeat_at_) {
        ui::Targets& on = dialog_ ? static_cast<ui::Targets&>(over_) : view_;
        const int was = std::exchange(on.focus, on.neighbour(on.focus, held_x_, held_y_));
        if (dialog_ && held_y_ && on.focus == was) over_.scroll(kWheel * (float)held_y_);
        view_.reveal();
        repeat_at_ = at + kRepeatEvery;
    }
    SDL_UpdateJoysticks();  // the main loop has switched SDL's own look at them off
    SDL_Event e;
    while (result == kNothing && SDL_PollEvent(&e)) {
        controls::turn(e);
        result = event(e);
        if (dialog_) {
            if (result == kBack) result = dialog_->cancel;
            if (result == kNothing || !told_) continue;
            dialog_.reset();
            told_ = false;
            if (result >= 0) result = kNothing;
        } else if (result == kBack) result = page.back >= 0 ? page.back : kNothing;
        else if (view_.is_info(result)) {
            tell_info();
            result = kNothing;
        } else if (view_.is_music(result)) {
            menu_audio::toggle_setup_music(disc_);
            result = kNothing;
        }
    }
    draw();
    if (result != kNothing) return result;
    if (SDL_GetWindowFlags(window_) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)) SDL_Delay(100);
    else rest();
    return kNothing;
}

int Stage::ask(const ui::SetupPage& page, bool takes_file, const std::function<bool()>& goes_on) {
    if (windowless_) return say(page.words), kClosed;
    for (;;)
        if (goes_on && !goes_on()) return kNothing;
        else if (const int result = frame(page); result != kNothing && (result != kDropped || takes_file)) return result;
}

int Stage::ask(ui::Dialog dialog, const std::function<bool()>& goes_on) {
    if (windowless_) return say(dialog.title + ": " + dialog.text), kClosed;
    dialog.within = true;
    over_.open(dialog);
    dialog_ = std::move(dialog);
    told_ = false;
    int result = kNothing;
    while ((result == kNothing || result == kDropped) && (!goes_on || goes_on())) result = frame(page_);
    dialog_.reset();
    return result;
}

int Stage::wait(const std::function<bool()>& done, const std::function<std::string()>& words, Uint64 limit, const windows::Options* options) {
    const Uint64 start = SDL_GetTicks();
    const auto over = [&] { return limit && SDL_GetTicks() - start >= limit; };
    while (!done() && !over() && (windowless_ || SDL_GetTicks() - start < kUnseen)) {
        if (!visible_) SDL_Delay(1);
        else if (frame(page_) == kClosed) return kClosed;
    }
    if (done() || windowless_) return done() ? 0 : kBack;
    if (!window_ && (!options || !open(*options))) return kClosed;
    ui::SetupPage page;
    page.back = 0;
    page.buttons = {{ui::text("opt_back"), ui::Button::Cancel}};
    for (const Uint64 shown = SDL_GetTicks();;) {
        page.words = words();
        const auto ended = [&] { return done() ? SDL_GetTicks() - shown >= kSeen : over(); };
        const int result = ask(page, false, [&] { return !ended() && words() == page.words; });
        if (result == kClosed) return result;
        if (result == 0) return kBack;
        if (ended()) return done() ? 0 : kBack;
    }
}

int Stage::choose(const ui::SetupPage& page, const std::string& title, browse::Walk& walk, std::string& path) {
    if (browse::only_ours()) return look_for(title, walk, path);
    struct Choice {
        std::mutex mutex;
        bool done = false, failed = false;
        std::string path;
    };
    auto* shared = new std::shared_ptr<Choice>(std::make_shared<Choice>());
    const std::shared_ptr<Choice> choice = *shared;
    const auto chosen = [](void* data, const char* const* files, int) {
        auto* held = static_cast<std::shared_ptr<Choice>*>(data);
        {
            std::lock_guard lock((*held)->mutex);
            (*held)->failed = !files;
            if (files && files[0]) (*held)->path = files[0];
            (*held)->done = true;
        }
        delete held;
    };
    const Uint64 start = SDL_GetTicks();
    SDL_ShowOpenFileDialog(chosen, shared, window_, nullptr, 0, SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS), false);
    ui::SetupPage waiting;
    waiting.words = ui::text(browse::kInstead ? "pick_waiting" : "pick_waiting_only");
    waiting.buttons = {{ui::text("opt_cancel"), ui::Button::Cancel}};
    if (browse::kInstead) waiting.buttons.push_back({ui::text("pick_here")});
    waiting.back = 0;
    for (;;) {
        const bool late = SDL_GetTicks() - start >= browse::kLate;
        const int result = frame(late ? waiting : page);
        if (result == kClosed || result == kDropped || (late && result == 0)) return path = result == kDropped ? dropped_ : "", result == 0 ? kBack : result;
        if (late && result == 1) return look_for(title, walk, path);
        std::lock_guard lock(choice->mutex);
        if (!choice->done) continue;
        path = choice->path;
        if (browse::kInstead && (choice->failed || (path.empty() && SDL_GetTicks() - start < browse::kNobody))) break;
        return !path.empty() ? 0 : choice->failed ? kNothing : kBack;
    }
    return look_for(title, walk, path);
}

pad_map::MenuButtons Stage::pad_buttons() const { return controls::in_menu(button_names::describe(SDL_GetGamepadFromID(pad_))); }

std::string Stage::list_hint() const {
    SDL_Gamepad* pad = SDL_GetGamepadFromID(pad_);
    int count = 0;
    SDL_JoystickID* all = pad ? nullptr : SDL_GetGamepads(&count);
    if (count > 0) pad = SDL_GetGamepadFromID(all[0]);
    SDL_free(all);
    const button_names::Pad about = button_names::describe(pad);
    return controls::choosing_hint(about, controls::in_menu(about));
}

int Stage::look_for(const std::string& title, browse::Walk& walk, std::string& path) {
    for (;;) {
        const browse::Page found = walk.page();
        const std::string hint = list_hint();
        ui::SetupPage page;
        page.list = true;
        page.words = title;
        for (const std::string& more : {found.where, found.note, hint})
            if (!more.empty()) page.words += "\n" + more;
        page.back = 0;
        page.line = walk.line(found);
        page.buttons = {{ui::text("opt_back"), ui::Button::Cancel}};
        for (const browse::Entry& e : found.entries) page.lines.push_back({e.name, found.where.empty() ? e.path.string() : "", e.folder});
        const int result = ask(page, true, [&, next = SDL_GetTicks() + browse::kAgain]() mutable {
            if (found.late && walk.changed(found)) return false;
            if (SDL_GetTicks() < next) return true;
            next = SDL_GetTicks() + browse::kAgain;
            return !walk.changed(found) && list_hint() == hint;
        });
        if (result == kClosed) return result;
        if (result == kDropped) return path = dropped_, result;
        if (result == kNothing) {
            if (const int i = line(); i >= 0 && i < (int)found.entries.size()) walk.stay_at(found.entries[(size_t)i]);
            continue;
        }
        if (result == 0) {
            if (!walk.up()) return kBack;
            continue;
        }
        const browse::Entry& e = found.entries[(size_t)result - 1];
        if (walk.choose(result - 1, e)) return path = browse::chosen(e.path).string(), 0;
    }
}

Stage::Work Stage::work(ui::SetupPage page, const Job& job) {
    using ui::Button;
    std::atomic<bool> finished{false};
    const pthread_t thread = platform::deep_thread([&] {
        job.work();
        finished = true;
    });
    const Uint64 start = SDL_GetTicks();
    Work result = Work::Done;
    page.info = job.info;
    page.buttons = {job.stop.empty() ? Button{ui::text("opt_cancel"), Button::Red} : Button{job.stop, Button::Cancel}};
    disc_ = job.disc;
    int told = -1;
    while (!finished) {
        const int seconds = (int)((SDL_GetTicks() - start) / 1000);
        if (job.optional && job.optional() && page.status != job.rest && !page.stopping) {
            page.status = job.rest, page.info = job.rest_info;
            page.buttons = {{job.rest_button, Button::Main}};
            if (dialog_ && !told_) dialog_.reset();
        }
        page.done = job.progress();
        if (windowless_) {
            if (const int now = std::min((int)(page.done * 100), 99); now != told) say("progress " + std::to_string((told = now) / 100.0f) + " " + page.status);
            SDL_Delay(kFrame);
            continue;
        }
        if (job.fixed && job.fixed() && !std::exchange(page.stopping, true) && dialog_ && !told_) dialog_.reset();
        page.detail = job.detail ? job.detail() : ui::text("work_detail", {std::to_string((int)(page.done * 100)), std::to_string(seconds / 60), std::to_string(seconds % 60)});
        const bool asking = dialog_ && !told_;
        const int pressed = frame(page);
        if (pressed == kClosed && result == Work::Cancelled) result = Work::Closed;
        if (result != Work::Done || pressed == kNothing || pressed == kDropped) continue;
        if (asking) dialog_.reset();
        if (pressed == kClosed || (asking && pressed == 1)) {
            result = pressed == kClosed ? Work::Closed : Work::Cancelled;
            dialog_.reset();
            told_ = false;
            page.buttons[0].text = ui::text("compile_stopping");
            page.stopping = true;
            job.cancel();
        } else if (!asking && pressed == 0 && !page.stopping && (!job.stop.empty() || (job.optional && job.optional()))) {
            if (!job.stop.empty()) result = Work::Cancelled;
            page.buttons[0].text = ui::text("compile_stopping");
            page.stopping = true;
            job.cancel();
        } else if (!asking && pressed == 0 && !page.stopping) {
            ui::Dialog question;
            question.title = job.stop_title;
            question.text = job.stop_text;
            question.buttons = {{ui::text("work_keep_going"), Button::Main}, {ui::text("work_stop"), Button::Red}};
            question.within = true;
            over_.open(question);
            dialog_ = std::move(question);
        }
    }
    pthread_join(thread, nullptr);
    disc_ = nullptr;
    menu_audio::setup_music(nullptr);
    dialog_.reset();
    told_ = false;
    return result;
}

void Stage::show(const ui::SetupPage& page) {
    turn_to(page);
    draw();
    rest();
}

bool Stage::pass(const SDL_Event& e) {
    if (window_) return event(e) != kClosed;
    if (e.type == SDL_EVENT_GAMEPAD_REMOVED) gone(e.gdevice.which);
    return true;
}

windows::Options Stage::place(windows::Options o) const {
    return window_ ? place_.of(window_) : o;
}

}  // namespace desktop
