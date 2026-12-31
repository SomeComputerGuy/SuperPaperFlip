#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef __APPLE__
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef __linux__
#include <dlfcn.h>
#include <signal.h>
#endif

#include <algorithm>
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

#include "../build_info.h"
#include "../crash_info.h"
#include "../deep_thread.h"
#include "../live.h"
#include "../platform.h"
#include "../recomp/build_code.h"
#include "../recomp/loader.h"
#include "../redraw/make_pictures.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "../vk/vk_window.h"
#include "crash_page.h"
#include "desktop.h"
#include "menu_audio.h"
#include "options.h"
#include "places.h"
#include "profiles.h"
#include "stage.h"
#include "updater.h"

namespace fs = std::filesystem;

namespace desktop {
namespace {

constexpr uint64_t kCovered = 4;
constexpr auto kCloseTime = std::chrono::seconds(5);

struct Arguments {
    std::string game;
    windows::Options windows;
    bool ok = true;
};

int fail(const std::string& why) {
    fprintf(stderr, "superpaperflip: %s\n", why.c_str());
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
    const fs::path base = set && *set == '/' ? fs::path(set) : fs::path(home && *home ? home : ".") / below_home;
    return (base / "superpaperflip").string();
}
#endif

Arguments read(int argc, char** argv) {
    Arguments a;
    for (int i = 1; i < argc; i++) {
        const std::string s = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (s == "--fullscreen") a.windows.fullscreen = true;
        else if (s == "--size" && value) a.ok &= sscanf(argv[++i], "%dx%d", &a.windows.width, &a.windows.height) == 2 && a.windows.width > 0 && a.windows.height > 0;
        else if (s == "--at" && value) a.ok &= sscanf(argv[++i], "%d,%d", &a.windows.x, &a.windows.y) == 2;
        else if (s[0] != '-' && a.game.empty()) a.game = s;
        else a.ok = false;
    }
    return a;
}

#ifdef __linux__
int display_gone(void*) {
    LOG("[exit] the X server is gone");
    end_process(1);
}

void watch_display() {
    signal(SIGPIPE, SIG_IGN);
    void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    using Handler = int (*)(void*);
    if (const auto set = x11 ? (Handler (*)(Handler))dlsym(x11, "XSetIOErrorHandler") : nullptr) set(display_gone);
}
#endif

[[noreturn]] void leave() {
    menu_audio::end();
    log_flush();
    SDL_Quit();
    _exit(0);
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

ui::SetupPage starting() {
    ui::SetupPage page;
    page.done = live::started();
    page.status = ui::text("game_starting");
    return page;
}

int say(Stage& stage, const windows::Options& options, const std::string& problem) {
    fprintf(stderr, "superpaperflip: %s\n", problem.c_str());
    if (!stage.open(options)) return 1;
    ui::SetupPage page;
    page.words = problem;
    page.problem = true;
    page.buttons = {{ui::text("opt_quit"), ui::Button::Main}};
    stage.ask(page);
    return 1;
}

}  // namespace

int run(int argc, char** argv) {
#ifdef _WIN32
    if (argc == 6 && !strcmp(argv[1], "--prepare-part")) {
        (void)freopen("NUL", "w", stderr);
        std::string why;
        const auto game = game::open(argv[2], why);
        return game && recomp::compile_part(game->source(), argv[3], argv[4], (size_t)atoll(argv[5])) ? 0 : 1;
    }
#endif
    Arguments a = read(argc, argv);
    if (!a.ok) return fail("usage: superpaperflip [GAME] [--size WIDTHxHEIGHT] [--fullscreen]");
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
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return fail(std::string("no window system: ") + SDL_GetError());
#ifdef __linux__
    watch_display();
#endif
    use_texts();
    Stage stage;
    std::error_code e;
    const fs::path code = places::portable().empty() ? cache / "code" : cache / "code" / recomp::machine_name();
    for (const fs::path& p : {data, cache / "shaders", code, state}) {
        fs::create_directories(p, e);
        if (e) return say(stage, a.windows, ui::text("pc_cannot_write", {p.string()}));
    }
    if (std::ifstream letters(cache / "shaders" / "pages" / "lettering.ttf", std::ios::binary); letters) ui::use_game_font({std::istreambuf_iterator<char>(letters), {}});
    if (!platform::lock_file((data / "lock").string(), false)) return say(stage, a.windows, ui::text("pc_running"));
    if (!platform::lock_file((data / "lock").string())) return say(stage, a.windows, ui::text("pc_cannot_write", {data.string()}));
    updater::use(data.string());
    options::load((data / "settings").string());
    profiles::first_start();
    a.windows.fullscreen |= options::number("fullscreen", 0) != 0;
    config::save_dir = (data / "save").generic_string();
    config::cache_dir = (cache / "shaders").generic_string();
    config::code_dir = code.generic_string();
    std::string path = a.game.empty() ? "" : fs::absolute(a.game, e).lexically_normal().generic_string();
    // an updated program starts with these again, in the folder that is entered here
    if (!path.empty()) std::replace_if(argv + 1, argv + argc, [&](const char* s) { return a.game == s; }, path.data());
    fs::current_path(state, e);
    install_crash_handler();
    crash_info::set("app", "SuperPaperFlip " + std::string(build::version()) + " (" + build::commit() + ")");
    if (!stage.open(a.windows)) return fail(std::string("cannot open a window: ") + SDL_GetError());
    if (!tell_of_crash(stage, a.windows, (state / "captures").string())) leave();
    const std::unique_ptr<game::Game> game = setup(stage, path);
    if (!game) leave();
    const auto redrawn = [&] { return redraw::larger(config::pictures_file(), game->version()); };
    const art::Larger larger = redrawn();
    stage.use(game->disc(), larger);
    std::string software;
    // for tests on a computer without a graphics card
    const bool any = getenv("SUPERPAPERFLIP_SOFTWARE_GRAPHICS") != nullptr;
    if (const auto found = windows::graphics(software); found == windows::Graphics::None || (found == windows::Graphics::Software && !any))
        return say(stage, a.windows, found == windows::Graphics::None ? ui::text("pc_no_vulkan") : ui::text("pc_slow_graphics", {software}));
    const auto updated = [&] {
        const updater::Next next = updater::at_start(stage);
        if (next == updater::Next::Quit) leave();
        return next == updater::Next::Restart;
    };
    const auto start_new = [&] {
        stage.close();
        menu_audio::end();
        SDL_Quit();
        log_flush();
        platform::unlock_file();
        return platform::start_again(argv, nullptr);
    };
    const bool new_player = fs::is_empty(code, e);
    if (!new_player && updated()) return start_new();
    if (!prepare(stage, a.windows, *game)) leave();
    if (new_player && updated()) return start_new();
    if (art::Larger now = larger ? nullptr : redrawn()) stage.use(game->disc(), std::move(now));

    if (!windows::open(stage.place(a.windows))) return fail(std::string("cannot open a window: ") + SDL_GetError());
    stage.show(starting());
    options::apply_all();
    controls::init();
    pthread_detach(platform::deep_thread([&] {
        platform::set_thread_name("boot");
        game::boot(*game);
    }));
    uint64_t covered = 0;
    for (bool open = true; open;) {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, windows::shown() ? 50 : 15)) {
            do {
                open &= windows::event(event) && stage.pass(event);
                controls::event(event);
            }
            while (SDL_PollEvent(&event));
        }
        windows::tick();
        if (!windows::shown()) {
            if (gfx::game_shown()) {
                windows::show();
                covered = gfx::frames_finished() + kCovered;
            } else stage.show(starting());
        } else if (stage.is_open()) {
            if (gfx::frames_finished() >= covered) stage.close();
        } else {
            windows::look_for_cover();
            updater::clean_up();
        }
    }
    if (!windows::shown()) {
        // The game is starting and cannot be stopped yet, but it may be drawing: its window and Vulkan have to last as long as the process.
        LOG("[exit] closed while the game was starting");
        end_process(0);
    }
    windows::keep_answering([&] { game->stop(); });
    std::thread([] {
        std::this_thread::sleep_for(kCloseTime);
        LOG("[exit] the window does not close");
        log_flush();
        _exit(0);
    }).detach();
    gfx::save_caches();
    windows::close();
    leave();
}

}  // namespace desktop

int main(int argc, char** argv) {
    const int result = desktop::run(argc, argv);
    log_flush();
    _exit(result);
}
