#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "../on_thread.h"
#include "../ui/dialog.h"
#include "../ui/setup_page.h"
#include "../ui/texts.h"
#include "browse.h"
#include "controls.h"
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
    // takes_file: then kDropped, too: a file was dropped on the window. kNothing: goes_on ended it
    int ask(const ui::SetupPage& page, bool takes_file = false, const std::function<bool()>& goes_on = nullptr);
    int line() const { return view_.focus - (int)page_.buttons.size(); }  // of the list on the page, the one chosen now
    int choose(const ui::SetupPage& page, const std::string& title, browse::Walk& walk, std::string& path);  // 0: path is chosen. kBack: nothing was. kNothing: there is no window for it
    bool wait(const ui::SetupPage& page) { return frame(page) != kClosed; }  // a little; what is pressed meanwhile does nothing
    // Goes on drawing until done(): what is done by then reads from a drive that can be slow or switched off. A page comes only when it takes long.
    // 0: done. kBack: the player did not wait for it, or limit (ms) was over
    int wait(const std::function<bool()>& done, const std::function<std::string()>& words, Uint64 limit = 0, const windows::Options* options = nullptr);
    // The same for what `work` returns, which runs on another thread. nothing: the player did not wait for it
    template <class F> auto apart(F work, const windows::Options& options) -> std::optional<std::invoke_result_t<F&>> {
        auto answer = on_thread(std::move(work));
        if (wait([&] { return ready(answer); }, [] { return ui::text("pick_late"); }, 0, &options) != 0) return std::nullopt;
        return answer.get();
    }
    const std::string& dropped() const { return dropped_; }
    int ask(ui::Dialog dialog, const std::function<bool()>& goes_on = nullptr);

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
    bool pass(const SDL_Event& e);
    void show(const ui::SetupPage& page);
    void use(std::shared_ptr<disc::Partition> disc, art::Larger larger);  // from now on the pages show the pictures of this game
    windows::Options place(windows::Options options) const;

private:
    int frame(const ui::SetupPage& page);
    int event(const SDL_Event& e);
    void tell_info();
    pad_map::MenuButtons pad_buttons() const;
    std::string list_hint() const;
    int look_for(const std::string& title, browse::Walk& walk, std::string& path);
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
    SDL_JoystickID pad_ = 0;  // used last
    Uint64 repeat_at_ = 0;
    SDL_JoystickID axis_of_ = 0;
    int axis_ = -1, held_x_ = 0, held_y_ = 0;
    float drag_ = 0;
    bool dragged_ = false;
    bool visible_ = false, told_ = false;
};

void use_texts(const std::string& chosen);  // a language, "": the system's
bool can_write(const std::string& language, const std::string& words);  // the system has a font with the letters of these

}  // namespace desktop
