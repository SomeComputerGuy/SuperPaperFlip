#include "game.h"

#include <cstring>
#include <ctime>
#include <filesystem>

#include "audio_out.h"
#include "crash_info.h"
#include "disc/image.h"
#include "guest_map.h"
#include "hud/state.h"
#include "live.h"
#include "recomp/loader.h"
#include "recomp/wii_program.h"
#include "runtime.h"
#include "states.h"
#include "system/devices.h"
#include "system/mods.h"
#include "system/rate.h"
#include "system/scenes.h"
#include "system/system.h"
#include "vk/vk_window.h"

namespace game {
namespace {

constexpr bool kOwnOptions = true;
std::string g_changed, g_accepted;

// The console's clock shows the local time, counted from 2000.
uint32_t seconds_now() {
    const time_t now = time(nullptr);
    tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
    const time_t shown = _mkgmtime(&local);
#else
    localtime_r(&now, &local);
    const time_t shown = timegm(&local);
#endif
    return (uint32_t)(shown - 946684800);
}

class PaperGame final : public Game {
public:
    // The disc's program with its map; nullptr: `why`, a text's name
    static std::unique_ptr<PaperGame> open(const std::string& path, std::string& why, std::string* file, const std::function<bool()>& stopped) {
        auto game = std::make_unique<PaperGame>();
        std::string error, incomplete, found = path;
        why = "game_unreadable";
        game->disc_ = open_disc(found, error, why, &incomplete, stopped);
        if (why == "game_wrong") return nullptr;
        if (game->disc_ && !game->load(found, error, why)) game->disc_ = nullptr;
        if (game->disc_) {
            crash_info::set("game", "game files: " + game->version());
            return game;
        }
        if (!incomplete.empty()) why = "pc_incomplete";
        if (file) *file = incomplete;
        LOG("[game] %s: %s", path.c_str(), error.c_str());
        return nullptr;
    }

    const recomp::Source& source() const override { return source_; }
    std::string version() const override {
        uint8_t head[8] = {};
        disc_->read(0, sizeof head, head);
        for (int i = 0; i < 6; i++)
            if (head[i] <= ' ' || head[i] > '~') head[i] = '?';
        return std::string(head, head + 6) + ", revision " + std::to_string(head[7]);
    }
    std::shared_ptr<disc::Partition> disc() const override { return disc_; }

    std::string renew(const std::string& path) override {
        std::string error, why = "game_unreadable", found = path;
        auto fresh = open_disc(found, error, why, nullptr, nullptr);
        wii::Bytes main, packed;
        if (!fresh || !fresh->file("/main.dol", main) || !fresh->file("rel/relF.bin", packed)) {
            LOG("[game] %s still can't be read: %s", path.c_str(), error.c_str());
            return why;
        }
        recomp::Program program;
        program.patch = nullptr;
        // the same program, and every file where the running game looks for it
        if (!wii::load_program(main, packed, program, error) || program.sha256 != program_.sha256 || !disc_->renew(std::move(fresh))) {
            LOG("[game] %s is another game now", path.c_str());
            return "disc_lost_other";
        }
        LOG("[game] %s can be read again", path.c_str());
        return "";
    }

    void prepare() override {
        live::Options options;
        options.loaded = [] { audio::flush(), hud::forget(); };
        live::connect(options);
        audio::init();
        console::g_on_sound = [](const int16_t* pairs, uint32_t count, uint32_t rate) {
            if (!scenes::fast()) audio::play(pairs, count, rate);
        };
        if (hud_.global) hud::connect(hud_, live::sent);
        console::set_module(std::move(module_));
        console::Start start{};
        start.disc = disc_.get(), start.program = &program_, start.map = map_;
        start.settings.save_folder = config::save_dir;
        start.settings.seconds = seconds_now();
        start.settings.language = language();
        start.settings.own_options = kOwnOptions;
        std::string error;
        if (!console::prepare(start, error)) fatal("the game can't be started: %s", error.c_str());
        const auto room = map_.find("mapName");
        states::open(config::states_dir, std::stoull(program_.sha256.substr(0, 16), nullptr, 16), room == map_.end() ? 0 : room->second);
    }

    void run() override {
        console::run(program_.entry);
        live::run_graphics();
    }

    void stop() override {
        audio::set_paused(true);
        live::stop();
    }

private:
    // `path` becomes the image in an archive. nullptr: it can't be read, or `why` is "game_wrong"
    static std::unique_ptr<disc::Partition> open_disc(std::string& path, std::string& error, std::string& why, std::string* incomplete, const std::function<bool()>& stopped) {
        std::error_code e;
        if (std::filesystem::exists(path + "/sys/boot.bin", e)) return disc::open_folder(path, error, incomplete);
        const auto image = disc::open_any(path, config::cache_dir.empty() ? "" : config::cache_dir + "/disc", error, stopped);
        if (image && image->game_id().compare(0, 3, "R8P")) return why = "game_wrong", nullptr;
        return image ? image->partition(error) : nullptr;
    }

    bool load(const std::string& path, std::string& error, std::string& why) {
        recomp::set_code_patch(nullptr);  // that of a copy opened before
        program_.patch = nullptr;
        uint8_t id[4] = {};
        console::Region region;
        disc_->read(0, sizeof id, id);
        if (memcmp(id, "R8P", 3)) return error = "another game", why = "game_wrong", false;
        if (!console::region_of((char)id[3], region)) return error = "unknown region " + std::to_string(id[3]), why = "game_unknown", false;
        wii::Bytes main, packed, module;
        if (!disc_->file("/main.dol", main) || !disc_->file("rel/relF.bin", packed)) return error = "it has no program", why = "game_wrong", false;
        if (!wii::load_program(main, packed, program_, error) || !wii::unpack_lz(packed, module, error) ||
            !wii::link_module(std::move(module), guestmap::kModuleBase, guestmap::kModuleBase + guestmap::kModuleSize, module_, error)) return false;
        const bool known = console::map_of(program_.sha256, map_);
        if (!known && !find_map()) return error = "unknown program " + program_.sha256, why = "game_unknown", false;
        g_changed = known ? "" : program_.sha256;
        if (!known && g_changed != g_accepted) return error = "changed program " + g_changed, why = "game_changed", false;
        if (!known) LOG("[game] a changed program, opened because the player said so: %s", program_.sha256.c_str());
        static recomp::CodePatch changes;
        changes = console::changes(map_, kOwnOptions);
        recomp::set_code_patch(&changes);
        program_.change(changes);
        source_.path = path, source_.id = program_.sha256, source_.natives = console::find_natives(map_);
        if (!mods::find_sites(program_, map_, source_.sites, error) || !rate::find_sites(program_, source_.sites, error)) return false;
        // without these places the second screen has the title's page in play
        if (!hud::find(program_, map_, hud_, error)) LOG("[game] no map of the level: %s", error.c_str()), hud_ = {}, error.clear();
        source_.load = [main = std::move(main), packed = std::move(packed), known](recomp::Program& p, std::string& err) {
            if (!wii::load_program(main, packed, p, err) || !p.discover(err)) return false;
            if (!known) p.sda2 = p.sda = 0;  // what somebody has added may use r2 and r13 for something else
            return true;
        };
        return true;
    }

    // The known version that a changed program was made from.
    bool find_map() {
        std::vector<recomp::Site> sites;
        std::string error;
        for (console::Map& map : console::all_maps()) {
            if (!console::fits(program_, map) || !mods::find_sites(program_, map, sites, error)) continue;
            map_ = std::move(map);
            return true;
        }
        return false;
    }

    // The European disc has five languages, the others one.
    uint8_t language() {
        uint8_t id[4] = {};
        disc_->read(0, sizeof id, id);
        console::Region region = console::Region::America;
        console::region_of((char)id[3], region);
        if (region == console::Region::Europe)
            for (const auto& [name, number] : {std::pair{"de", 2}, {"fr", 3}, {"es", 4}, {"it", 5}})
                if (config::language == name) return (uint8_t)number;
        return console::default_language(region);
    }

    std::shared_ptr<disc::Partition> disc_;
    recomp::Program program_;
    wii::Module module_;
    console::Map map_;
    recomp::Source source_;
    hud::Addresses hud_{};
};

}  // namespace

std::unique_ptr<Game> open(const std::string& path, std::string& why, std::string* file, const std::function<bool()>& stopped) { return PaperGame::open(path, why, file, stopped); }

std::string changed() { return g_changed; }
void accept(const std::string& program) { g_accepted = program; }

void boot(Game& game) {
    std::string error;
    if (!mem::init(&error)) fatal("cannot set up the game's memory: %s", error.c_str());
    if (!recomp::load_game_code(game.source(), config::code_dir, error)) fatal("the game's code can't be loaded: %s", error.c_str());
    mem::index_functions();
    crash_info::index_functions();
    game.prepare();
    gfx::init();
    game.run();
}

}  // namespace game
