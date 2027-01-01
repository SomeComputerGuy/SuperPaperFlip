#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "../ui/dialog.h"
#include "../ui/setup_page.h"
#include "desktop.h"
#include "sdl_painter.h"

namespace desktop {

class Stage {
public:
    static constexpr int kNothing = -1, kClosed = -2, kBack = -3, kDropped = -4;

    explicit Stage(bool windowless) : windowless_(windowless) {}  // then it says everything on stdout, and each question is answered with kClosed
    ~Stage() { close(); }
    bool open(const windows::Options& options);
    bool windowless() const { return windowless_; }
    bool is_open() const { return window_ != nullptr; }
    void close();
    int ask(const ui::SetupPage& page, bool takes_file = false);  // then kDropped, too: a file was dropped on the window
    const std::string& dropped() const { return dropped_; }
    int ask(ui::Dialog dialog);

    enum class Work { Done, Cancelled, Closed };
    struct Job {
        std::string info, stop_title, stop_text;
        std::function<float()> progress;
        std::function<bool()> optional;  // the rest is: the button ends the work without a question
        std::string rest, rest_info, rest_button;
        std::function<void()> work, cancel;
        std::shared_ptr<disc::Partition> disc;  // its music is played meanwhile
        std::string stop;  // on the button, which then ends the work without a question
        std::function<std::string()> detail;
        std::function<bool()> fixed;  // it can no longer be stopped
    };
    Work work(ui::SetupPage page, const Job& job);
    bool wait(const ui::SetupPage& page) { return frame(page) != kClosed; }  // a little; what is pressed meanwhile does nothing
    bool pass(const SDL_Event& e);
    void show(const ui::SetupPage& page);
    void use(std::shared_ptr<disc::Partition> disc, art::Larger larger);  // from now on the pages show the pictures of this game
    windows::Options place(windows::Options options) const;

private:
    int frame(const ui::SetupPage& page);
    int event(const SDL_Event& e);
    void tell_info();
    void toggle_fullscreen();
    void tell(ui::Dialog dialog);
    void draw();
    void rest();
    void take_scene();
    void turn_to(const ui::SetupPage& page);
    float seconds() const { return (float)(SDL_GetTicks() - started_) / 1000; }

    const bool windowless_;
    SDL_Window* window_ = nullptr;
    windows::Options place_;
    SDL_Renderer* renderer_ = nullptr;
    std::unique_ptr<SdlPainter> painter_;
    ui::Canvas canvas_;
    ui::SetupView view_;
    ui::DialogView over_;
    ui::SetupPage page_;
    std::optional<ui::Dialog> dialog_;
    std::string shown_, dropped_;
    std::shared_ptr<disc::Partition> disc_;
    std::unique_ptr<art::Scene> coming_;  // until it is ready
    Uint64 fades_ = 0;  // since when the page before does
    Uint64 next_ = 0;   // when the next picture is due, in nanoseconds
    const Uint64 started_ = SDL_GetTicks();
    bool visible_ = false, axis_ = false, told_ = false;
};

void use_texts(const std::string& chosen);  // a language, "": the system's

}  // namespace desktop
