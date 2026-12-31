#include "stage.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <utility>

#include "../build_info.h"
#include "../deep_thread.h"
#include "../platform.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "menu_audio.h"
#include "options.h"

extern "C" const char superpaperflip_licenses[], superpaperflip_licenses_end[];

namespace desktop {
namespace {

constexpr Uint64 kPicture = SDL_NS_PER_SECOND / 60, kSlack = SDL_NS_PER_MS;
constexpr int kCovers = 4, kFrame = 16, kStick = 20000, kRest = 8000, kWheel = 3;
constexpr Uint16 kNintendo = 0x057E;
constexpr float kFade = 400;
constexpr ui::Color kDim = 0x99203448;

void say(std::string words) {
    std::replace(words.begin(), words.end(), '\n', ' ');
    printf("%s\n", words.c_str());
    fflush(stdout);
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
    window_ = SDL_CreateWindow("SuperPaperFlip", o.width, o.height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    renderer_ = window_ ? SDL_CreateRenderer(window_, nullptr) : nullptr;
    if (!renderer_) {
        close();
        return false;
    }
    if (o.x != SDL_WINDOWPOS_CENTERED) SDL_SetWindowPosition(window_, o.x, o.y);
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
    coming_ = std::make_unique<art::Scene>(std::make_shared<art::Studio>(std::move(disc), config::cache_dir + "/pages", art::Studio::For::Pages, std::move(larger)));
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
        return on.at(x * density, y * density);
    };
    const auto move = [&](int dx, int dy) {
        const int was = std::exchange(on.focus, on.neighbour(on.focus, dx, dy));
        if (dialog_ && dy && on.focus == was) over_.scroll(kWheel * (float)dy);
    };
    const auto press = [&] { return on.focus >= 0 ? on.focus : kNothing; };
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return kClosed;
    case SDL_EVENT_MOUSE_MOTION:
        if (const int i = point(e.motion.x, e.motion.y); i >= 0 && on.pressed < 0) on.focus = i;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e.button.button == SDL_BUTTON_LEFT && (on.pressed = point(e.button.x, e.button.y)) >= 0) on.focus = on.pressed;
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int was = on.pressed;
        if (e.button.button == SDL_BUTTON_LEFT) on.pressed = -1;
        if (e.button.button == SDL_BUTTON_LEFT && was >= 0 && point(e.button.x, e.button.y) == was) return was;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (dialog_) over_.scroll(-kWheel * e.wheel.y);
        break;
    case SDL_EVENT_KEY_DOWN:
        switch (e.key.key) {
        case SDLK_LEFT: move(-1, 0); break;
        case SDLK_RIGHT: move(1, 0); break;
        case SDLK_UP: move(0, -1); break;
        case SDLK_DOWN: move(0, 1); break;
        case SDLK_TAB:
            on.focus = on.next(on.focus, e.key.mod & SDL_KMOD_SHIFT ? -1 : 1);
            break;
        case SDLK_ESCAPE:
            if (!e.key.repeat) return kBack;
            break;
        case SDLK_F11: toggle_fullscreen(); break;
        case SDLK_RETURN:
            if (e.key.mod & SDL_KMOD_ALT) {
                toggle_fullscreen();
                break;
            }
            [[fallthrough]];
        case SDLK_KP_ENTER:
        case SDLK_SPACE:
            if (!e.key.repeat) return press();
            break;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED: SDL_OpenGamepad(e.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTX && e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY) break;
        if (abs(e.gaxis.value) < kRest) axis_ = false;
        else if (abs(e.gaxis.value) > kStick && !axis_) {
            const int way = e.gaxis.value > 0 ? 1 : -1;
            axis_ = true;
            e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? move(way, 0) : move(0, way);
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: move(-1, 0); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: move(1, 0); break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: move(0, -1); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: move(0, 1); break;
        case SDL_GAMEPAD_BUTTON_START: return press();
        case SDL_GAMEPAD_BUTTON_EAST: return press();  // which jumps in the game, the lower one cancels
        // Players of other controllers than Nintendo's are used to selecting with it (Android's Pads.pageKey).
        case SDL_GAMEPAD_BUTTON_SOUTH: return SDL_GetGamepadVendorForID(e.gbutton.which) == kNintendo ? kBack : press();
        case SDL_GAMEPAD_BUTTON_BACK: return kBack;
        default: break;
        }
        break;
    case SDL_EVENT_DROP_FILE:
        dropped_ = e.drop.data ? e.drop.data : "";
        return dropped_.empty() ? kNothing : kDropped;
    default: break;
    }
    return kNothing;
}

void Stage::turn_to(const ui::SetupPage& page) {
    page_ = page;
    std::string now = page.words;
    for (const ui::Button& b : page.buttons) now += "\n" + b.text;
    if (now == shown_) return;
    shown_ = now;
    view_.pressed = -1;
    view_.focus = page.buttons.empty() || page.buttons[0].look == ui::Button::Red ? -1 : 0;
    for (size_t i = 0; i < page.buttons.size(); i++)
        if (page.buttons[i].look == ui::Button::Main) view_.focus = (int)i;
}

void Stage::tell(ui::Dialog dialog) {
    dialog.within = true;
    over_.open(dialog);
    dialog_ = std::move(dialog);
    told_ = true;
}

void Stage::tell_info() {
    ui::Dialog d;
    d.text = page_.info;
    d.buttons = {{ui::text("opt_ok"), ui::Button::Close}};
    tell(std::move(d));
}

int Stage::frame(const ui::SetupPage& page) {
    turn_to(page);
    int result = kNothing;
    SDL_Event e;
    while (result == kNothing && SDL_PollEvent(&e)) {
        result = event(e);
        if (dialog_) {
            if (result == kBack) result = dialog_->cancel;
            if (result == kNothing || !told_) continue;
            dialog_.reset();
            told_ = false;
            if (result >= 0) result = kNothing;
        } else if (result == kBack) result = kNothing;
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

int Stage::ask(const ui::SetupPage& page, bool takes_file) {
    if (windowless_) return say(page.words), kClosed;
    for (;;)
        if (const int result = frame(page); result != kNothing && (result != kDropped || takes_file)) return result;
}

int Stage::ask(ui::Dialog dialog) {
    if (windowless_) return say(dialog.title + ": " + dialog.text), kClosed;
    dialog.within = true;
    over_.open(dialog);
    dialog_ = std::move(dialog);
    told_ = false;
    int result = kNothing;
    while (result == kNothing || result == kDropped) result = frame(page_);
    dialog_.reset();
    return result;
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
        if (job.fixed && job.fixed()) page.stopping = true;
        page.detail = job.detail ? job.detail() : ui::text("work_detail", {std::to_string((int)(page.done * 100)), std::to_string(seconds / 60), std::to_string(seconds % 60)});
        const bool asking = dialog_ && !told_;
        const int pressed = frame(page);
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

bool Stage::pass(const SDL_Event& e) { return !window_ || event(e) != kClosed; }

windows::Options Stage::place(windows::Options o) const {
    if (!window_) return o;
    o.fullscreen = SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN;
    if (o.fullscreen) return o;
    SDL_GetWindowSize(window_, &o.width, &o.height);
    SDL_GetWindowPosition(window_, &o.x, &o.y);
    return o;
}

}  // namespace desktop
