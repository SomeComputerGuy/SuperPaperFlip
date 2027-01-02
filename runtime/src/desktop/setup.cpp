#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "../backup.h"
#include "../disc/files.h"
#include "../disc/image.h"
#include "../on_thread.h"
#include "../runtime.h"
#include "../ui/texts.h"
#include "browse.h"
#include "options.h"
#include "places.h"
#include "stage.h"

namespace desktop {
namespace {

namespace fs = std::filesystem;
using ui::Button;
using ui::text;

constexpr const char *kGame = "game", *kAccepted = "game_accepted";  // the options that keep the place of the player's copy, and which changed program may run
constexpr uint64_t kMegabyte = 1 << 20;
constexpr int kSearchDepth = 3;
constexpr size_t kMostFound = 8;
constexpr std::chrono::seconds kSearchTime{6};
constexpr std::chrono::milliseconds kLook{100}, kStuck{1000};

const std::vector<std::string> kImages = {"rvz", "wbfs", "iso", "wia", "gcz", "ciso", "nfs"};

using Stop = std::shared_ptr<std::atomic<bool>>;
Stop new_stop() { return std::make_shared<std::atomic<bool>>(false); }

bool right_disc(const fs::path& game) {
    if (std::ifstream boot(game / "sys" / "boot.bin", std::ios::binary); boot) {
        char id[3] = {};
        return boot.read(id, sizeof id) && std::string(id, 3) == "R8P";
    }
    std::string why;
    const auto image = disc::Image::open(game.string(), why);
    return image && image->game_id().starts_with("R8P");
}

// An archive would have to be unpacked to be sure, so its name decides
bool named_like_the_game(const fs::path& archive) {
    std::string name;
    for (char c : archive.stem().string())
        if (c >= 'A' && c <= 'Z') name += (char)(c + 'a' - 'A');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) name += c;
    return name.find("superpapermario") != name.npos || name.find("r8p") != name.npos;
}

// Looks for the game by itself, so that a player with only a controller need not walk through folders
class Finder {
public:
    ~Finder() { stop(); }

    void start() {
        stop();
        drives_ = browse::drives();
        now_ = std::make_shared<Now>();
        on_thread([now = now_, drives = drives_] { return run(*now, drives), true; });
    }
    void stop() {
        if (now_) now_->stop = true;
        now_ = nullptr;
    }
    bool drives_changed() const { return browse::drives() != drives_; }
    bool done() const { return now_ && now_->done; }
    struct Found {
        fs::path at;
        bool folder;
        std::string place;  // as it is shown
        bool operator==(const Found&) const = default;
    };
    std::vector<Found> found() const { return done() ? now_->found : std::vector<Found>(); }

private:
    struct Now {
        std::atomic<bool> stop{false}, done{false};
        std::vector<Found> found;
    };

    static void run(Now& now, const std::vector<fs::path>& drives) {
        try {
            look_for(now, drives);
        } catch (const std::exception& e) {  // the files are not the player's choice: what was found until then counts
            LOG("[setup] search: %s", without_paths(e).c_str());
        }
        now.done = true;
    }

    static void look_for(Now& now, const std::vector<fs::path>& drives) {
        std::vector<std::pair<fs::path, int>> from = {{browse::downloads(), 2}};
        std::vector<fs::path> tops = drives;
        tops.insert(tops.begin(), browse::home());
        for (const fs::path& top : tops) from.push_back({top / "Emulation" / "roms" / "wii", 2});
        for (const fs::path& top : tops) from.push_back({top, kSearchDepth});
        std::erase_if(from, [](const auto& top) { return browse::is_remote(top.first); });
        const auto end = std::chrono::steady_clock::now() + kSearchTime;
        browse::search(from, [&](const fs::path& at, bool folder) {
            if (now.stop || std::chrono::steady_clock::now() > end || now.found.size() == kMostFound) return browse::Go::Stop;
            const bool disc = folder && browse::is_disc(at);
            if (disc || (!folder && browse::has_ending(at, kImages)) ? right_disc(at) : !folder && browse::is_archive(at) && named_like_the_game(at)) now.found.push_back({at, folder, places::shown(at.parent_path())});
            return disc || (folder && at.filename() == "steamapps") ? browse::Go::Past : browse::Go::On;
        });
    }

    std::vector<fs::path> drives_;
    std::shared_ptr<Now> now_;
};

// A game that the player chose on a network drive is copied here, so the drive is not needed afterwards
fs::path own_folder(const fs::path& data) { return data / "game"; }

// For each copy a folder of its own: one that was left can still be writing when the next begins
fs::path fresh(const fs::path& in) {
    static std::atomic<int> count{0};
    return in / std::to_string(++count);
}

bool is_below(const fs::path& folder, const fs::path& path) { return std::mismatch(folder.begin(), folder.end(), path.begin(), path.end()).first == folder.end(); }

bool is_in(const fs::path& folder, const fs::path& path) {
    std::error_code e;
    for (fs::path at = fs::canonical(path, e); at.has_relative_path(); at = at.parent_path())
        if (fs::equivalent(at, folder, e)) return true;
    return is_below(folder, path);
}

// Shared with the thread that copies: a drive that is gone can hold it for long, and it is left behind then
struct Copying {
    folders::Copy job;
    fs::path game;  // below the folder that is made
    std::atomic<float> done{0};
    std::atomic<bool> stop{false}, gone{false};
};

class Setup {
public:
    Setup(Stage& stage, const fs::path& data) : stage_(stage), data_(data) { remove_left(); }

    std::unique_ptr<game::Game> run(const std::string& given) {
        Next next = Next::Ask;
        if (!given.empty()) next = take(given, false, browse::kGiveUp);
        else if (const std::string last = options::word(kGame); !last.empty()) next = take(last, false, browse::kGiveUp);
        if (next == Next::Ask && !stage_.windowless() && browse::only_ours()) finder_.start();
        while (next == Next::Ask) next = welcome();
        return next == Next::Ready ? std::move(game_) : nullptr;
    }

private:
    enum class Next { Ask, Ready, Closed };

    // What a copy that was cut off has left. Out of the way first, because the next one can begin while this is deleted
    void remove_left() const {
        std::error_code e;
        const fs::path left = data_ / "game-left";
        for (const fs::path& unfinished : {data_ / "game-copying", data_ / "game-before-copy"}) {
            if (!fs::exists(unfinished, e)) continue;
            fs::path to = fresh(left);
            while (fs::exists(to, e)) to = fresh(left);
            fs::create_directories(left, e);
            fs::rename(unfinished, to, e);
        }
        if (fs::exists(left, e)) on_thread([left] {
            std::error_code e;
            return fs::remove_all(left, e);
        });
    }

    Next refuse(const std::string& path, const std::string& why) {
        problem_ = places::shown(path) + "\n" + why;
        return Next::Ask;
    }

    Next missing(const std::string& path, bool chosen) {
        again_ = path;
        again_chosen_ = chosen;
        return refuse(path, text("game_gone", {fs::path(path).filename().string()}));
    }

    Next welcome() {
        ui::SetupPage page;
        page.info = text("setup_welcome");
        if (places::from_hidden_copy()) page.info += "\n\n" + text("portable_hidden");
        page.words = problem_;
        page.problem = !problem_.empty();
        if (stage_.windowless()) page.words = "wrong-input game " + page.words;
        page.buttons = {{text("menu_about"), Button::Normal}, {text("opt_quit"), Button::Normal}, {text("setup_choose"), again_.empty() ? Button::Main : Button::Normal}};
        if (!again_.empty()) page.buttons.push_back({text("folder_try_again"), Button::Main});
        const std::vector<Finder::Found> found = finder_.found();
        if (!found.empty()) {
            page.list = true;
            page.words = text("pick_found") + (page.problem ? "\n" + problem_ : "");
            for (const auto& [at, folder, place] : found) page.lines.push_back({at.filename().string(), place, folder});
        }
        const int pressed = stage_.ask(page, true, [&, looking = !finder_.done(), next = SDL_GetTicks() + browse::kAgain]() mutable {
            if (!browse::only_ours()) return true;
            if (looking && finder_.done()) return looking = false, finder_.found() == found;
            if (SDL_GetTicks() < next) return true;
            next = SDL_GetTicks() + browse::kAgain;
            if (finder_.drives_changed()) finder_.start(), looking = true;
            return true;
        });
        switch (pressed) {
        case Stage::kNothing: return Next::Ask;
        case Stage::kClosed:
        case 1: return Next::Closed;
        case Stage::kDropped: return drop(stage_.dropped());
        case 0: return stage_.ask(about()) == Stage::kClosed ? Next::Closed : Next::Ask;
        default: break;
        }
        if (const int i = pressed - (int)page.buttons.size(); i >= 0) return take(found[(size_t)i].at.string(), true);
        if (pressed == 3) return take(std::string(again_), again_chosen_, browse::kGiveUp);
        if (!walk_) {
            browse::Question question{.want = browse::Want::File, .endings = kImages, .discs = true};
            question.endings.insert(question.endings.end(), browse::kArchives.begin(), browse::kArchives.end());
            walk_.emplace(std::move(question));
        }
        std::string path;
        switch (stage_.choose(page, text("setup_choose"), *walk_, path)) {
        case Stage::kClosed: return Next::Closed;
        case Stage::kDropped: return drop(path);
        case Stage::kNothing: return problem_ = text("pc_no_chooser"), Next::Ask;
        case 0: return take(path, true);
        default: return Next::Ask;
        }
    }

    Next drop(const std::string& path) {
        if (!places::out_of_reach(path)) return take(path, true);
        again_.clear();
        problem_ = text("pc_out_of_reach", {path});
        return Next::Ask;
    }

    // true: it is done. Else the player did not wait, or the drive at `path` has not answered in time
    template <class Answer> bool wait(const Answer& answer, const fs::path& path, Uint64 limit, Next& next) {
        browse::silent(path);  // asks the drive now, so that the page knows at once what to say
        const int end = stage_.wait([&] { return ready(answer); }, [&] { return text(browse::silent(path) ? "pick_late" : "check_running"); }, limit);
        next = end == Stage::kClosed ? Next::Closed : Next::Ask;
        return end == 0;
    }

    struct Seen {
        bool there = false, copy = false;
        bool packed = false;  // and to be copied: what is in it shows only afterwards
    };

    static Seen see(const fs::path& path, bool chosen) {
        std::error_code e;
        Seen s;
        s.there = fs::exists(path, e);
        s.copy = chosen && s.there && places::to_copy(path);
        s.packed = s.copy && browse::is_archive(path) && !fs::is_directory(path, e);
        return s;
    }

    // chosen: here, by the player. A game that was given at the start or is in use already stays where it is. `limit`: how long its drive may take
    Next take(const std::string& path, bool chosen, Uint64 limit = 0) {
        problem_.clear();
        again_.clear();
        if (stage_.windowless() && browse::away(path, std::chrono::milliseconds(browse::kGiveUp))) return missing(path, chosen);
        Next next;
        const auto answer = on_thread([path, chosen] { return see(path, chosen); }).share();
        if (!wait(answer, path, limit, next)) return limit && next == Next::Ask ? missing(path, chosen) : next;
        const Seen& seen = answer.get();
        if (!seen.there) return missing(path, chosen);
        if (!seen.packed && !open(path, path, next)) return next;
        std::string in_use = path;
        if (seen.copy) {
            game_.reset();
            if (!copy(path, seen.packed, in_use, next) || !open(in_use, path, next)) return next;
        }
        const fs::path own = own_folder(data_);
        // a start with another game does not replace the one that was copied
        if (chosen || !is_below(own, options::word(kGame))) options::set(kGame, in_use);
        std::error_code e;
        if (chosen && !is_in(own, in_use)) fs::remove_all(own, e);
        return Next::Ready;
    }

    struct Opened {
        std::unique_ptr<game::Game> game;
        std::string why, file, changed;
    };

    static Opened open_now(const std::string& path, const std::string& accepted, const Stop& stop) {
        static std::mutex one;  // one that was left is still unpacking to the same folder
        std::lock_guard lock(one);
        Opened o;
        if (*stop) return o;
        game::accept(accepted);
        o.game = game::open(path, o.why, &o.file, [stop] { return stop->load(); });
        o.changed = game::changed();
        return o;
    }

    // `path`: what the player knows it as
    bool open(const std::string& game, const std::string& path, Next& next) {
        for (std::string accepted;;) {
            const Stop stop = new_stop();
            auto answer = on_thread([game, stop, program = accepted.empty() ? options::word(kAccepted) : accepted] { return open_now(game, program, stop); });
            if (!wait(answer, game, 0, next)) return *stop = true, false;
            Opened o = answer.get();
            if (o.game && !accepted.empty()) {
                backup::play(o.game->version().substr(0, 4));
                const auto kept = on_thread(backup::keep_save).share();
                if (!wait(kept, places::all().at(folders::Kind::Save), 0, next)) return false;
                if (kept.get()) options::set(kAccepted, accepted);
                else o.game.reset(), o.why = "save_not_kept", o.file = fs::path(path).filename().string();
            }
            if (o.game) {
                if (o.changed.empty()) options::forget(kAccepted);  // the next time with a changed copy the save from then is kept, too
                game_ = std::move(o.game);
                return true;
            }
            if (o.why == "game_changed") {
                o.file = fs::path(path).filename().string();
                ui::Dialog d;
                d.title = text("game_changed_title");
                d.text = text(o.why, {o.file});
                d.buttons = {{text("opt_cancel"), Button::Cancel}, {text("load_anyway"), Button::Red}};
                const int pressed = stage_.windowless() ? 0 : stage_.ask(d);
                if (pressed == Stage::kClosed) return next = Next::Closed, false;
                if (pressed == 1) {
                    accepted = o.changed;
                    continue;
                }
            }
            next = refuse(path, not_opened(o.why, o.file));
            return false;
        }
    }

    // `packed`: it is opened before it takes the place of the copy that was there
    bool copy(const std::string& path, bool packed, std::string& copied, Next& next) {
        next = Next::Ask;
        std::error_code e;
        const fs::path made = fresh(data_ / "game-copying");
        fs::create_directories(made.parent_path(), e);
        const auto now = std::make_shared<Copying>();
        now->job = {.kind = folders::Kind::States, .from = {}, .to = made, .progress = [now = now.get()](uint64_t at, uint64_t total) {
            now->done = (float)((double)at / (double)std::max<uint64_t>(1, total));
            return !now->stop;
        }};
        auto running = on_thread([now, path] {
            std::error_code e;
            const disc::Files all = disc::files_of(path);
            now->job.from = all.folder;
            now->game = all.game;
            const folders::Result r = all.whole ? folders::copy_files(now->job, all.files) : folders::Result::NotWritten;
            now->gone = r == folders::Result::NotWritten && !now->stop && !fs::exists(path, e);
            return std::optional(r);
        });
        ui::SetupPage page;
        page.status = text("folder_copying");
        const Stage::Work end = stage_.work(page, {.info = text("pc_copy_info"), .stop_title = text("folder_stop_title"), .progress = [&] { return now->done.load(); },
            .work = [&] {
                while (!ready(running) && !now->stop) running.wait_for(kLook);
                running.wait_for(kStuck);
            }, .cancel = [&] { now->stop = true; }});
        if (end == Stage::Work::Closed) next = Next::Closed;
        if (end != Stage::Work::Done || !ready(running)) return false;
        const folders::Result result = running.get().value_or(folders::Result::NotWritten);
        if (now->gone) return next = missing(path, true), false;
        if (result != folders::Result::Done) {
            const uint64_t need = now->job.need, free = now->job.free;
            problem_ = result == folders::Result::NoSpace ? text("space_title") + ". " + text("space_text", {std::to_string(need / kMegabyte), std::to_string(free / kMegabyte), std::to_string((need - std::min(need, free)) / kMegabyte + 1)})
                                                          : text(result == folders::Result::Different ? "folder_different" : "folder_not_written");
            return false;
        }
        if (packed) {
            const bool good = open((made / now->game).string(), path, next);
            game_.reset();
            if (!good) return fs::remove_all(made, e), false;
        }
        if (put_in_place(made)) return copied = (own_folder(data_) / now->game).generic_string(), true;
        problem_ = text("folder_not_written");
        return false;
    }

    // what is in made takes the place of the game that was there
    bool put_in_place(const fs::path& made) const {
        std::error_code e;
        const fs::path game = own_folder(data_), before = data_ / "game-before-copy";
        fs::remove_all(before, e);
        fs::rename(game, before, e);
        fs::rename(made, game, e);
        if (e) {
            fs::rename(before, game, e);
            return false;
        }
        remove_left();
        return true;
    }

    Stage& stage_;
    const fs::path data_;
    Finder finder_;
    std::optional<browse::Walk> walk_;  // stays where the player was
    std::unique_ptr<game::Game> game_;
    std::string problem_;
    std::string again_;  // what was not there
    bool again_chosen_ = false;
};

}  // namespace

std::unique_ptr<game::Game> setup(Stage& stage, const std::string& data, const std::string& given) { return Setup(stage, data).run(given); }

}  // namespace desktop
