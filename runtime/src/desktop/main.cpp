#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef __APPLE__
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../audio_out.h"
#include "../backup.h"
#include "../build_info.h"
#include "../crash_info.h"
#include "../deep_thread.h"
#include "../folders.h"
#include "../live.h"
#include "../platform.h"
#include "../recomp/build_code.h"
#include "../recomp/loader.h"
#include "../redraw/make_pictures.h"
#include "../runtime.h"
#include "../states.h"
#include "../ui/texts.h"
#include "../vk/vk_window.h"
#include "best_menu.h"
#include "browse.h"
#include "controls.h"
#include "crash_page.h"
#include "desktop.h"
#include "display_keeper.h"
#include "files_menu.h"
#include "last_session.h"
#include "lossless.h"
#include "lost_disc.h"
#include "map_view.h"
#include "menu.h"
#include "menu_audio.h"
#include "options.h"
#include "overlay.h"
#include "places.h"
#include "profiles.h"
#include "shortcuts.h"
#include "stage.h"
#include "steam_overlay.h"
#include "teach.h"
#include "updater.h"

namespace fs = std::filesystem;

namespace desktop {
namespace {

constexpr uint64_t kCovered = 4;
constexpr auto kCacheTime = std::chrono::seconds(20), kCloseTime = std::chrono::seconds(5), kWriteTime = std::chrono::seconds(60);
constexpr const char* kPlace = "SUPERPAPERFLIP_WINDOW";  // of the window, for the program that starts in place of this one

struct Arguments {
    std::string game;
    windows::Options windows;
    bool prepare = false, ok = true;
};

int fail(const std::string& why) {
    fprintf(stderr, "superpaperflip: %s\n", why.c_str());
    log_flush();
#if defined(_WIN32) || defined(__APPLE__)
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SuperPaperFlip", why.c_str(), nullptr);
#endif
    return 1;
}

#ifdef _WIN32
std::string folder(const char* name) { return ((places::portable().empty() ? fs::path(platform::local_folder()) / "SuperPaperFlip" : places::portable()) / name).string(); }
#elif defined(__APPLE__)
fs::path folder(const char* in_library, const char* name) {
    if (!places::portable().empty()) return places::portable() / name;
    const char* home = getenv("HOME");
    return fs::path(home && *home ? home : ".") / "Library" / in_library / "SuperPaperFlip";
}

void log_to(const fs::path& file) {
    struct stat now{}, nothing{};
    if (fstat(STDERR_FILENO, &now) != 0 || stat("/dev/null", &nothing) != 0 || now.st_rdev != nothing.st_rdev) return;
    std::error_code e;
    fs::create_directories(file.parent_path(), e);
    const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    if (fd < 0) return;
    dup2(fd, STDERR_FILENO);
    ::close(fd);
}
#else
std::string folder(const char* variable, const char* below_home, const char* name) {
    if (!places::portable().empty()) return (places::portable() / name).string();
    const char* set = getenv(variable);
    const char* home = getenv("HOME");
    // Flatpak before 1.14 does not set XDG_STATE_HOME
    if (!set && places::in_flatpak() && getenv("XDG_DATA_HOME")) return (fs::path(getenv("XDG_DATA_HOME")).parent_path() / below_home / "superpaperflip").string();
    const fs::path base = set && *set == '/' ? fs::path(set) : fs::path(home && *home ? home : ".") / below_home;
    return (base / "superpaperflip").string();
}
#endif

Arguments read(int argc, char** argv) {
    Arguments a;
    for (int i = 1; i < argc; i++) {
        const std::string s = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (s == "--prepare") a.prepare = true;
        else if (s.starts_with("--game=")) a.game = s.substr(7);
        else if (s == "--fullscreen") a.windows.fullscreen = true;
        else if (s == "--size" && value) a.ok &= sscanf(argv[++i], "%dx%d", &a.windows.width, &a.windows.height) == 2 && a.windows.width > 0 && a.windows.height > 0;
        else if (s == "--at" && value) a.ok &= sscanf(argv[++i], "%d,%d", &a.windows.x, &a.windows.y) == 2;  // from versions up to 0.0.3
        else if (s[0] != '-' && a.game.empty()) a.game = s;
        else a.ok = false;
    }
    if (const char* place = getenv(kPlace)) a.windows.take(place);
    unsetenv(kPlace);
    return a;
}

// The player reads what to do, the log has the reason
int no_window(const char* what) {
    LOG("[window] %s: %s", what, SDL_GetError());
    return fail(ui::text("pc_no_window"));
}

int g_left = 0;

[[noreturn]] void leave() {
    options::written(kCloseTime);
    menu_audio::end();
    log_flush();
    SDL_Quit();
    _exit(g_left);
}

#ifndef _WIN32
bool has_desktop_files() {
    const char* set = getenv("XDG_DATA_DIRS");
    std::istringstream folders(set && *set ? set : "/usr/local/share:/usr/share");
    std::error_code e;
    for (std::string f; std::getline(folders, f, ':');)
        if (fs::exists(fs::path(f) / "mime/mime.cache", e)) return true;
    return false;
}
#endif

using folders::Kind;

void use_folders() {
    std::error_code e;
    for (const Kind kind : {Kind::Save, Kind::States})
        if (!places::all().custom(kind)) fs::create_directories(places::all().at(kind), e);
    config::save_dir = places::all().at(Kind::Save).generic_string();
    config::states_dir = places::all().at(Kind::States).generic_string();
    backup::use(config::save_dir, config::states_dir, "settings.txt", options::take);
}

// What the options left to be done before the game runs. false: some files are still there.
bool tidy(const fs::path& data, const fs::path& cache) {
    bool done = places::all().carry_out();
    const std::pair<const char*, fs::path> all[] = {{"forget_shaders", cache / "shaders"}, {"remove_game", data / "game"}, {"remove_game", cache / "code"}, {"remove_game", cache / "code-pictures"}, {"remove_game", cache / "shaders"}};
    for (const auto& [option, folder] : all) {
        if (!options::number(option, 0)) continue;
        std::error_code e;
        fs::remove_all(folder, e);
        done &= !e;
    }
    for (const char* option : {"forget_shaders", "remove_game"})
        if (options::number(option, 0)) options::set(option, 0);
    return done;
}

// a state that is being written, other files and the settings, and a save of the game
void finish_writing(game::Game& game) {
    files_menu::stop();
    for (const auto until = std::chrono::steady_clock::now() + kWriteTime; (states::working() || files_menu::working()) && std::chrono::steady_clock::now() < until;) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    options::written(kWriteTime);
    game.stop();
}

ui::SetupPage starting() {
    ui::SetupPage page;
    page.done = live::started();
    page.status = ui::text("game_starting");
    return page;
}

int say(Stage& stage, const windows::Options& options, const std::string& problem) {
    if (!stage.windowless()) fprintf(stderr, "superpaperflip: %s\n", problem.c_str());
    if (!stage.open(options)) return 1;
    ui::SetupPage page;
    page.words = problem;
    page.problem = true;
    page.buttons = {{ui::text("opt_quit"), ui::Button::Main}};
    stage.ask(page);
    return 1;
}

bool try_again(Stage& stage, const windows::Options& options, const char* title, const std::string& problem) {
    if (!stage.is_open() && !stage.open(options)) return false;
    ui::Dialog q;
    q.title = ui::text(title);
    q.text = ui::text(problem);
    q.buttons = {{ui::text("opt_quit"), ui::Button::Cancel}, {ui::text("folder_try_again"), ui::Button::Main}};
    q.first = 1;
    q.cancel = -1;
    return stage.ask(std::move(q)) == 1;
}

}  // namespace

int run(int argc, char** argv) {
    if (const int result = display_keeper::run(argc, argv); result >= 0) return result;
#ifdef _WIN32
    if (argc == 6 && !strcmp(argv[1], "--prepare-part")) {
        (void)freopen("NUL", "w", stderr);
        return recomp::compile_part(argv[2], argv[3], argv[4], (size_t)atoll(argv[5])) ? 0 : 1;
    }
#endif
    Arguments a = read(argc, argv);
    if (!a.ok) return fail("usage: superpaperflip [GAME] [--size WIDTHxHEIGHT] [--fullscreen] [--prepare --game=GAME]");
    g_left = a.prepare;
#ifdef _WIN32
    const fs::path data = folder("data"), cache = folder("cache"), state = folder("state");
    std::error_code made;
    fs::create_directories(state, made);
    fs::create_directories(data, made);
    if (platform::lock_file((data / "lock").string(), false)) platform::log_to((state / "log.txt").string());
#elif defined(__APPLE__)
    const fs::path data = folder("Application Support", "data"), cache = folder("Caches", "cache"), state = folder("Logs", "state");
    std::error_code made;
    fs::create_directories(data, made);
    if (platform::lock_file((data / "lock").string(), false)) log_to(state / "log.txt");
    setenv("MVK_CONFIG_FAST_MATH_ENABLED", "0", 0);
    setenv("MVK_CONFIG_LOG_LEVEL", "1", 0);
#else
    const fs::path data = folder("XDG_DATA_HOME", ".local/share", "data"), cache = folder("XDG_CACHE_HOME", ".cache", "cache"),
                   state = folder("XDG_STATE_HOME", ".local/state", "state");
#endif
    SDL_SetAppMetadata("SuperPaperFlip", nullptr, "io.github.somecomputerguy.superpaperflip");
#ifndef _WIN32
    if (!has_desktop_files()) SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, "0");
#endif
    if (!SDL_Init(a.prepare ? 0 : SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        const std::string why = SDL_GetError();
        options::load((data / "settings").string());
        use_texts(options::word("language"));
        SDL_SetError("%s", why.c_str());
        return no_window("no window system");
    }
#ifdef __linux__
    watch_display();
    if (!a.prepare) steam_overlay::start();
#endif
    options::load((data / "settings").string());
    use_texts(options::word("language"));
    Stage stage(a.prepare);
    std::error_code e;
    const fs::path code = places::portable().empty() ? cache / "code" : cache / "code" / recomp::machine_name();
    const auto cannot_write = [&](const fs::path& p) {
        const fs::path& own = places::portable();
        if (!own.empty() && !places::by_launcher() && !folders::writable(own)) return ui::text("portable_read_only", {own.string()});
        return ui::text("pc_cannot_write", {p.string()});
    };
    for (const fs::path& p : {data, cache / "shaders", code, state}) {
        fs::create_directories(p, e);
        if (e) return say(stage, a.windows, cannot_write(p));
    }
    if (std::ifstream letters(cache / "shaders" / "pages" / "lettering.ttf", std::ios::binary); letters) ui::use_game_font({std::istreambuf_iterator<char>(letters), {}});
    if (!platform::lock_file((data / "lock").string(), false)) return say(stage, a.windows, ui::text("pc_running"));
    if (!platform::lock_file((data / "lock").string())) return say(stage, a.windows, cannot_write(data));
    options::use_own((data / "this-computer").string(), (data / "settings").string());
    places::load(data, {cache, state, data / "game", data / "game-copying", data / "game-before-copy", data / "game-left"});
    if (!places::wait(stage, a.windows)) leave();
    const auto apart = [&](auto work) {
        auto done = places::at_start(stage, a.windows, std::move(work));
        if (!done) leave();
        return std::move(*done);
    };
    const std::vector<fs::path> needed = places::all().needed();
    // without a player it goes on with a folder that is gone, but not with one whose drive would be waited for at every file
    if ((!a.prepare || std::any_of(needed.begin(), needed.end(), [](const fs::path& p) { return browse::away(p); })) && !places::reachable(stage, a.windows)) leave();
    if (!apart(places::lock)) return say(stage, a.windows, ui::text("pc_running"));
    const std::string settings_file = places::all().at(Kind::Settings).string();
    apart([&] {
        options::load(settings_file);
        if (options::number("reset_settings", 0)) options::reset(kWriteTime);
        return true;
    });
    const std::string language = options::word("language");
    use_texts(language);
    updater::use(data.string());
    lossless::use(data.string());
    profiles::first_start();
    const bool tidied = apart([&] { return tidy(data, cache); });
    fs::create_directories(cache / "shaders", e);
    fs::create_directories(code, e);
    if (options::number("safe_start", 0)) options::set("safe_start", 0), options::be_plain();
    use_folders();
    std::string not_restored = apart(backup::finish);
    // not started before: settings changed in the game would be lost when the next start completes or undoes the restore
    while (not_restored == "restore_not_ended") {
        if (!try_again(stage, a.windows, "backup_title", not_restored)) leave();
        not_restored = apart(backup::finish);
    }
    apart([] { return backup::remove_unfinished(places::unfinished_backup().string()), true; });
    fs::remove(cache / "shaders" / "settings.txt", e);  // of a backup that was cut short
    if (options::number("wii_controllers", 0)) SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII, "1");
    // before the copy: it has the restored save
    if (!a.prepare && !places::change(stage, a.windows)) leave();
    if (!apart(places::lock)) return say(stage, a.windows, ui::text("pc_running"));
    use_folders();
    if (const std::string settings = places::all().at(Kind::Settings).string(); settings != settings_file) apart([&] { return options::load(settings), true; });
    if (options::word("language") != language) use_texts(options::word("language"));
    teach::recall();
    const bool fullscreen = options::number("fullscreen", 0) != 0;
    if (!a.windows.handed_over) a.windows.fullscreen |= fullscreen;
    else if (options::exchanged()) a.windows.fullscreen = fullscreen;
    config::cache_dir = (cache / "shaders").generic_string();
    config::code_dir = code.generic_string();
    std::string path = a.game.empty() ? "" : fs::absolute(a.game, e).lexically_normal().generic_string();
    if (path.empty() && options::word("game").empty()) fs::remove_all(cache / "shaders" / "disc", e);  // of the copy that was played before
    fs::current_path(state, e);
    install_crash_handler();
    crash_info::set("app", "SuperPaperFlip " + std::string(build::version()) + " (" + build::commit() + ")");
    if (!stage.open(a.windows)) return no_window("cannot open a window");
    if (!a.prepare) {
        const AfterCrash next = ask_after_crash(stage, a.windows, (state / "captures").string(), path.empty() ? options::word("game") : path);
        if (next == AfterCrash::Leave) leave();
        if (next == AfterCrash::Safe) options::be_plain();
    }
    const std::unique_ptr<game::Game> game = setup(stage, data.string(), path);
    if (!game) leave();
    backup::play(game->version().substr(0, 4));
    const auto redrawn = [&] { return redraw::larger(config::pictures_file(), game->version()); };
    const art::Larger larger = redrawn();
    stage.use(game->disc(), larger);
    if (a.prepare) {
        if (!prepare(stage, a.windows, *game)) leave();
        return 0;
    }
    std::string software;
    // for tests on a computer without a graphics card
    const bool any = getenv("SUPERPAPERFLIP_SOFTWARE_GRAPHICS") != nullptr;
    if (const auto found = windows::graphics(software); found == windows::Graphics::None || (found == windows::Graphics::Software && !any))
        return say(stage, a.windows, found == windows::Graphics::None ? ui::text("pc_no_vulkan") : ui::text("pc_slow_graphics", {software}));
    const auto updated = [&] {
        if (options::is_plain()) return false;  // it would start again, and as usual
        const updater::Next next = updater::at_start(stage);
        if (next == updater::Next::Quit) leave();
        return next == updater::Next::Restart;
    };
    const auto close_all = [&] {
        stage.close();
        menu_audio::end();
        SDL_Quit();
    };
    const auto start_again = [&](windows::Options place) {
        place.handed_over = !options::exchanged();  // other settings decide about full screen, too
        if (!place.handed_over) place.fullscreen = false;
        setenv(kPlace, place.text().c_str(), 1);
        std::vector<std::string> words = {argv[0]};
        // not when the player wants to choose another copy
        if (!path.empty() && !options::word("game").empty()) words.push_back(path);
        std::vector<char*> again;
        for (std::string& w : words) again.push_back(w.data());
        again.push_back(nullptr);
        options::written(kCloseTime);
        log_flush();
        platform::unlock_file();
        return platform::start_again(again.data());
    };
    const auto start_new = [&](const windows::Options& place) {
        close_all();
        return start_again(place);
    };
    const bool new_player = fs::is_empty(code, e);
    if (!new_player && updated()) return start_new(stage.place(a.windows));
    if (!prepare(stage, a.windows, *game)) {
        if (options::word("game").empty()) return start_new(stage.place(a.windows));
        leave();
    }
    if (new_player && updated()) return start_new(stage.place(a.windows));
    if (art::Larger now = larger ? nullptr : redrawn()) stage.use(game->disc(), std::move(now));

    if (!windows::open(stage.place(a.windows))) return say(stage, a.windows, ui::text("pc_no_window"));  // windows.cpp has logged why
    stage.show(starting());
    options::apply_all();
    controls::init();
    menu::prepare(*game, larger ? larger : redrawn());
    map_view::prepare(game->disc(), larger ? larger : redrawn());
    if (!tidied) menu::tell(ui::text("pc_not_deleted"));
    if (!not_restored.empty()) menu::tell(ui::text(not_restored));
    last_session::prepare();
    start_begins();
    pthread_detach(platform::deep_thread([&] {
        platform::set_thread_name("boot");
        game::boot(*game);
    }));
    using menu::Wish;
    Wish wish = Wish::None;
    uint64_t covered = 0;
    // SDL would look at the controllers every millisecond, and at everything else as well: done here instead, less often while the game runs.
    SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");
    for (bool open = true; open && wish == Wish::None;) {
        SDL_Event event;
        SDL_UpdateJoysticks();
        if (SDL_WaitEventTimeout(&event, menu::is_open() ? menu::patience() : map_view::patience(controls::connected() ? 3 : windows::shown() ? 50 : 15))) {
            do {
                if (event.type == SDL_EVENT_AUDIO_DEVICE_ADDED && !event.adevice.recording) audio::output_added();
                controls::turn(event);
                if (overlay::event(event) || map_view::event(event)) continue;
                controls::event(event);
                if (menu::is_open()) menu::event(event);
                open &= windows::event(event) && stage.pass(event);
            }
            while (SDL_PollEvent(&event));
        }
        if (!open) break;
        windows::tick();
        controls::tick();
        last_session::tick();
        shortcuts::tick();
        start_goes_on(windows::shown());
        const bool wanted = controls::options_wanted();
        if (!windows::shown()) {
            if (gfx::game_shown() || (live::disc_lost() && windows::in_front())) {
                windows::show();
                covered = gfx::frames_finished() + kCovered;
            } else if (live::disc_lost() && !states::waits_at_start()) open &= lost_disc::at_start(stage);
            else stage.show(starting());
        } else if (stage.is_open()) {
            if (gfx::frames_finished() >= covered || live::disc_lost()) stage.close();
        } else {
            if (wanted) {
                overlay::settings_opened();
                overlay::offers() ? best_menu::offer() : menu::open();
            }
            wish = menu::tick();
            map_view::tick();
            overlay::tick();
            windows::look_for_cover();
            updater::clean_up();
        }
    }
    SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "1");
    if (!windows::shown()) {
        // The game is starting and cannot be stopped yet, but it may be drawing: its window and Vulkan have to last as long as the process.
        LOG("[exit] closed while the game was starting");
        start_over();
        last_session::closed_at_start();
        options::written(kCloseTime);
        end_process(0);
    }
    map_view::close();
    menu::close(false);
    overlay::hide();
    controls::end();
    start_over();
    last_session::leave();
    windows::keep_answering([&] { finish_writing(*game); });
    const windows::Options place = windows::place();
    const bool restart = wish == Wish::Restart;
    using Clock = std::chrono::steady_clock;  // SDL_Quit() ends the one of SDL
    static std::atomic<bool> starting_again{false};
    static std::atomic<Clock::time_point> patience;
    const auto restart_once = [&] {
        if (starting_again.exchange(true))
            for (;;) std::this_thread::sleep_for(std::chrono::hours(1));
        LOG("[exit] starting again");
        return start_again(place);
    };
    const Clock::time_point stopped = Clock::now();
    patience = stopped + kCacheTime;
    std::thread([&] {
        while (Clock::now() < patience.load()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (starting_again) return;
        LOG("[exit] the window does not close");
        log_flush();
        _exit(restart ? restart_once() : 0);
    }).detach();
    gfx::save_caches();
    const Clock::time_point written = Clock::now();
    patience = written + kCloseTime;
    windows::close();
    const auto ms = [](Clock::duration d) { return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); };
    LOG("[exit] caches written in %lld ms, window closed in %lld ms", ms(written - stopped), ms(Clock::now() - written));
    if (!restart) leave();
    close_all();
    return restart_once();
}

}  // namespace desktop

int main(int argc, char** argv) {
    const int result = desktop::run(argc, argv);
    log_flush();
    _exit(result);
}
