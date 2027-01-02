#include "make_pictures.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>

#include "../sha256.h"
#include "../art/picture.h"
#include "../recomp/wii_program.h"
#include "../runtime.h"
#include "changed.h"
#include "emblems.h"
#include "enlarge.h"
#include "heads.h"
#include "painted.h"
#include "pictures.h"
#include "pixels.h"
#include "rebuilt.h"

namespace redraw {
namespace {

constexpr uint64_t kWorthIt = 200ull << 20;    // so much more storage than kReserve has to be free before it goes on
// Names of texts: why some pictures are missing.
constexpr const char *kNotWritten = "why_not_written", *kChip = "why_chip", *kUnread = "why_unread", *kNoMemory = "why_no_memory";
constexpr uint64_t kBytesPerTexel = 600;       // that a picture in work takes, measured
constexpr uint64_t kByProcessor = 3500;        // and the network besides, when the processor runs it, measured; no more than for kPart texels
constexpr size_t kPart = 212 * 212;            // (enlarge.cpp)
constexpr int kDeaths = 2;                     // so often the app may have died while a picture was drawn
constexpr size_t kFailures = 3;                // in a row: then it is the graphics chip, not the picture
constexpr int kOpenings = 2;                   // so often the app may have died while the chip was tried
// So many runs in a row may have ended with the app, without a new picture or with fewer than kSteady. That is more than two bad
// pictures can cause, so it is the driver.
constexpr int kEnded = 2 * kDeaths + 1, kEndedEarly = 10;
constexpr size_t kSteady = 100;
constexpr uint64_t kDeadPart = 4;               // when more than 1/4 of the file does not count any more, it is written again

bool storage_has(const std::string& path, uint64_t bytes) {
    std::error_code none;
    const auto space = std::filesystem::space(path_of(path).parent_path(), none);
    return none || space.available >= bytes;
}

std::vector<uint32_t> halved(const std::vector<uint32_t>& large, int w, int h) {
    std::vector<uint32_t> out(size_t(w / 2) * (h / 2));
    for (int y = 0; y < h / 2; y++)
        for (int x = 0; x < w / 2; x++) {
            const uint32_t* a = &large[size_t(2 * y) * w + 2 * x];
            const uint32_t from[4] = {a[0], a[1], a[w], a[w + 1]};
            uint32_t alpha = 0, sum[3]{};
            for (const uint32_t v : from) alpha += v >> 24;
            for (const uint32_t v : from)
                for (int c = 0; c < 3; c++) sum[c] += (v >> 8 * c & 255) * (alpha ? v >> 24 : 1);
            const uint32_t all = alpha ? alpha : 4;
            uint32_t v = (alpha + 2) / 4 << 24;
            for (int c = 0; c < 3; c++) v |= (sum[c] + all / 2) / all << 8 * c;
            out[size_t(y) * (w / 2) + x] = v;
        }
    return out;
}

constexpr int kRepeated = 12;  // whole blocks, and more than a drawing part needs to know around it

// A texture that repeats goes on behind its edges with its other side; so that no seam shows, that is there while it is drawn.
Drawing with_sides(const art::Picture& p, int beside, int above) {
    Drawing d{p.w + 2 * beside, p.h + 2 * above, {}};
    d.texels.reserve(size_t(d.w) * d.h);
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) d.texels.push_back(p.pixels[size_t((y - above + kRepeated * p.h) % p.h) * p.w + (x - beside + kRepeated * p.w) % p.w]);
    return d;
}

// How a picture shows through where it does: soft edges, shadows, glass. It is a picture of its own, in grey.
struct Veil {
    Drawing drawing;
    std::vector<Color> clean, large;
};

Veil veil_of(Drawing d) {
    round_off(d);
    Veil v{std::move(d), {}, {}};
    for (uint32_t& t : v.drawing.texels) {
        const float a = float(t >> 24);
        v.clean.push_back({a, a, a});
        t |= 0xFFu << 24;
    }
    return v;
}

// Light and shadow without any edge are as good as they are.
bool has_edges(const art::Picture& p) {
    constexpr int kEdge = 64;
    const auto apart = [](uint32_t a, uint32_t b) {
        int most = std::abs(int(a >> 24) - int(b >> 24));
        for (int c = 0; c < 24; c += 8) most = std::max(most, std::abs(int((a >> c & 255) * (a >> 24)) - int((b >> c & 255) * (b >> 24))) / 255);
        return most >= kEdge;
    };
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const uint32_t* t = &p.pixels[size_t(y) * p.w + x];
            if ((x && apart(t[0], t[-1])) || (y && apart(t[0], t[-p.w]))) return true;
        }
    return false;
}

// The picture is grey, and as bright as it is opaque: games use such ones as masks, by either.
bool is_mask(const Drawing& d) {
    return std::ranges::all_of(d.texels, [](uint32_t t) { return t == (t >> 24) * 0x01010101u; });
}

struct Job {
    uint64_t texture;
    Drawing drawing;
    int beside, above;  // texels that were added there on both sides
    std::optional<Veil> veil;
    bool mask;  // the veil is all there is
    std::vector<Color> clean, large;
    std::shared_ptr<const Emblem> emblem;
    uint64_t bytes;  // of memory, taken from Room
    std::vector<std::vector<uint32_t>> smaller;  // levels, from the disc
    const Way* way = nullptr;                    // it is made without the network (rebuilt.h)
    std::optional<Drawing> next_to_it = {};      // what that needs besides
    std::vector<uint32_t> icon = {};             // made from a larger picture (heads.h)
    bool ready() const { return way || !icon.empty(); }  // needs neither the chip nor the network

    // What the chip did not do. False: that failed, or was stopped.
    bool enlarge(Enlarger& enlarger, const Stop& stop) {
        if (veil && veil->large.empty() && (veil->large = enlarger.run_by_processor(veil->clean, veil->drawing, stop)).empty()) return false;
        return ready() || mask || !large.empty() || !(large = enlarger.run_by_processor(clean, drawing, stop)).empty();
    }
};

// How opaque. The network makes every edge a sharp one, which is right for edges only: a soft shadow or glow is enlarged softly.
std::vector<uint8_t> opacity(Veil& v) {
    correct_colors(v.large, v.clean, v.drawing);
    const int w = v.drawing.w, h = v.drawing.h;
    auto at = [&](int x, int y) { return v.clean[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)][0]; };
    struct Range {
        float least = 255, most = 0;
        void add(float a) { least = std::min(least, a), most = std::max(most, a); }
    };
    auto around = [&](int x, int y, int reach) {
        Range r;
        for (int b = -reach; b <= reach; b++)
            for (int a = -reach; a <= reach; a++) r.add(at(x + a, y + b));
        return r;
    };
    // at an edge the next texels differ as much as those further away
    std::vector<float> edge(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const Range near = around(x, y, 1), far = around(x, y, 3);
            const float part = std::clamp(((near.most - near.least) / std::max(far.most - far.least, 16.0f) - 0.65f) / 0.25f, 0.0f, 1.0f);
            edge[size_t(y) * w + x] = part * part * (3 - 2 * part);
        }
    std::vector<float> wide(edge.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int b = std::max(0, y - 1); b <= std::min(h - 1, y + 1); b++)
                for (int a = std::max(0, x - 1); a <= std::min(w - 1, x + 1); a++) wide[size_t(y) * w + x] = std::max(wide[size_t(y) * w + x], edge[size_t(b) * w + a]);
    std::vector<uint8_t> out(v.large.size());
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < w * kTimes; x++) {
            const float px = (float(x) + 0.5f) / kTimes - 0.5f, py = (float(y) + 0.5f) / kTimes - 0.5f;
            const int x0 = int(std::floor(px)), y0 = int(std::floor(py));
            // the cubic B-spline
            auto weights = [](float t) { return std::array<float, 4>{(1 - t) * (1 - t) * (1 - t) / 6, (3 * t * t * t - 6 * t * t + 4) / 6, (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6, t * t * t / 6}; };
            const std::array<float, 4> across = weights(px - float(x0)), down = weights(py - float(y0));
            float soft = 0;
            for (int b = 0; b < 4; b++)
                for (int a = 0; a < 4; a++) soft += at(x0 + a - 1, y0 + b - 1) * across[a] * down[b];
            auto part = [&](int a, int b) { return wide[size_t(std::clamp(b, 0, h - 1)) * w + std::clamp(a, 0, w - 1)]; };
            const float r = px - float(x0), d = py - float(y0);
            const float sharp = (part(x0, y0) * (1 - r) + part(x0 + 1, y0) * r) * (1 - d) + (part(x0, y0 + 1) * (1 - r) + part(x0 + 1, y0 + 1) * r) * d;
            const size_t i = size_t(y) * w * kTimes + x;
            const Range near = around(x / kTimes, y / kTimes, 1);  // never more or less than there
            const float drawn = std::clamp((v.large[i][0] + v.large[i][1] + v.large[i][2]) / 3, near.least, near.most);
            out[i] = uint8_t(soft + (drawn - soft) * sharp + 0.5f);
        }
    return out;
}

// Nothing: it isn't there, or can't be read.
std::optional<art::Picture> picture_in(disc::Partition& disc, const char* name, uint64_t texture) {
    std::vector<uint8_t> file;
    if (!disc.file(name, file)) return {};
    const art::Bytes tpl(file);
    art::Picture p;
    for (uint32_t i = 0; i < art::pictures(tpl); i++)
        if (art::picture(tpl, i, p) && p.texture == texture) return p;
    return {};
}

// The picture itself, or nothing.
std::vector<uint32_t> draw(Job& j, const Stop& stop) {
    if (!j.icon.empty()) return j.icon;
    if (j.way) {
        std::vector<uint32_t> now = rebuilt(*j.way, j.drawing, j.next_to_it ? &*j.next_to_it : nullptr, stop);
        if (now.empty()) LOG("[redraw] %016llX is not what it should be and stays as it is", (unsigned long long)j.texture);
        if (is_mask(j.drawing))
            for (uint32_t& t : now) t = (t >> 24) * 0x01010101u;
        return now;
    }
    std::vector<uint8_t> edge;
    if (j.veil) edge = opacity(*j.veil);
    if (std::vector<uint8_t> heart = heart_outline(j.texture, j.drawing.w, j.drawing.h); !heart.empty()) edge = std::move(heart);
    if (j.mask) {
        j.large.resize(edge.size());
        for (size_t i = 0; i < edge.size(); i++) j.large[i].fill(edge[i]);
    } else correct_colors(j.large, j.clean, j.drawing);
    if (const Fine fine = too_fine_for_shapes(j.texture); fine == Fine::Sign || fine == Fine::Number) {
        std::vector<uint8_t> opaque;
        for (size_t i = 0; i < j.drawing.texels.size(); i++) opaque.push_back(j.veil ? uint8_t(j.veil->clean[i][0]) : j.drawing.texels[i] >> 24);
        if (std::vector<uint8_t> even = part_in_two(j.drawing, opaque, j.clean, j.large, fine == Fine::Number); !even.empty()) edge = std::move(even);
    } else if (fine == Fine::No && !j.veil && !j.emblem) draw_shapes(j.drawing, j.clean, j.large, edge, light_at_rim(j.texture));
    if (loses_lines(j.texture)) bring_back(j.drawing, j.clean, j.large);
    if (edge.empty()) edge = outline(j.drawing);
    if (edge.empty()) return {};
    if (loses_rim(j.texture)) fill_edge(j.drawing, edge, j.large);
    if (j.emblem) put_on(*j.emblem, j.drawing, j.large);
    heart_glare(j.texture, j.drawing.w, j.drawing.h, j.large);
    cardboard(j.texture, j.drawing.w, j.drawing.h, j.large);
    const int w = (j.drawing.w - 2 * j.beside) * kTimes, h = (j.drawing.h - 2 * j.above) * kTimes;
    std::vector<uint32_t> now(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t from = size_t(y + j.above * kTimes) * j.drawing.w * kTimes + x + j.beside * kTimes;
            uint32_t& to = now[size_t(y) * w + x];
            to = uint32_t(edge[from]) << 24;
            for (int c = 0; c < 3; c++) to |= uint32_t(std::clamp(j.large[from][c], 0.0f, 255.0f) + 0.5f) << 8 * c;
        }
    return now;
}

std::vector<uint8_t> finish(Job& j, Packing packing, const Stop& stop) {
    std::vector<uint32_t> now = draw(j, stop);
    if (now.empty()) return {};
    int w = (j.drawing.w - 2 * j.beside) * kTimes, h = (j.drawing.h - 2 * j.above) * kTimes;
    std::vector<uint8_t> out;
    out.reserve(packed_bytes(uint32_t(w), uint32_t(h), kLevels + uint32_t(j.smaller.size())));
    for (uint32_t l = 0; l < kLevels; l++) {
        if (l) now = halved(now, w, h), w /= 2, h /= 2;
        pack(now, w, h, packing, out);
    }
    for (const std::vector<uint32_t>& level : j.smaller) {
        w = std::max(w / 2, 1), h = std::max(h / 2, 1);
        pack(level, w, h, packing, out);
    }
    return out;
}

// The memory for pictures in work. One that needs more than all of it is drawn alone.
class Room {
public:
    explicit Room(uint64_t all) : all_(all) {}
    uint64_t take(uint64_t bytes) {
        std::unique_lock lock(mutex_);
        bytes = std::min(bytes, all_);
        given_.wait(lock, [&] { return taken_ + bytes <= all_; });
        taken_ += bytes;
        return bytes;
    }
    void give(uint64_t bytes) {
        const std::scoped_lock lock(mutex_);
        taken_ -= bytes;
        given_.notify_one();
    }

private:
    std::mutex mutex_;
    std::condition_variable given_;
    uint64_t all_, taken_ = 0;
};

// From the thread that feeds the graphics chip to those that do the rest. It is short: what waits in it is lost when the app is closed.
class Queue {
public:
    explicit Queue(size_t most) : most_(most) {}
    void put(Job j) {
        std::unique_lock lock(mutex_);
        taken_.wait(lock, [&] { return jobs_.size() < most_; });
        jobs_.push_back(std::move(j));
        filled_.notify_one();
    }
    bool take(Job& j) {
        std::unique_lock lock(mutex_);
        filled_.wait(lock, [&] { return !jobs_.empty() || ended_; });
        if (jobs_.empty()) return false;
        j = std::move(jobs_.front());
        jobs_.pop_front();
        taken_.notify_one();
        return true;
    }
    void end() {
        const std::scoped_lock lock(mutex_);
        ended_ = true;
        filled_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable filled_, taken_;
    const size_t most_;
    std::deque<Job> jobs_;
    bool ended_ = false;
};

}  // namespace

// What is redrawn of a game. Raise it when that becomes more: the next start adds the rest, and what is there stays. The same with
// the rules, by which some are drawn again.
// The graphics chip can't show what is made. Where it only can't make it, the processor does.
static std::string no_use_for(const std::string& chip) { return "shows none, " + chip; }

static std::string all_of(const std::string& version) { return version + ", 3, " + std::to_string(kRules); }

static std::string damaged(const std::vector<std::string>& files, const std::string& version) {
    shasum::Sha256 sum;
    for (const std::string& name : files) sum.update(name.c_str(), name.size() + 1);
    uint8_t out[32];
    sum.final(out);
    std::string s = "damaged in " + version + ", ";
    for (const uint8_t b : out) s += "0123456789abcdef"[b >> 4], s += "0123456789abcdef"[b & 15];
    return s;
}

static std::string own_driver() {
#ifdef __ANDROID__
    const char* const folder = getenv("SUPERPAPERFLIP_REDRAW_DRIVER_DIR");
    if (superpaperflip_vulkan && folder) return std::string("driver, ") + folder;
#endif
    return "";
}

static bool takes_own_driver(const Pictures& pictures) {
    const std::string driver = own_driver();
    if (driver.empty() || pictures.ended_by(driver) < kOpenings) return !driver.empty();
#ifdef __ANDROID__
    LOG("[redraw] the app ended while its own graphics driver started: the system's is used");
    superpaperflip_vulkan = nullptr;
#endif
    return false;
}

bool done(const std::string& path, const std::string& version) {
    const std::shared_ptr<Pictures> pictures = Pictures::open(path);
    if (pictures) takes_own_driver(*pictures);
    return pictures && (pictures->finished(all_of(version)) || (pictures->gave_up() && pictures->gave_up(no_use_for(Enlarger::chip()))));
}

art::Larger larger(const std::string& path, const std::string& version) {
    const std::shared_ptr<Pictures> pictures = done(path, version) ? Pictures::open(path) : nullptr;
    if (!pictures || !pictures->count()) return {};
    return [pictures](uint64_t texture, int most, art::Picture& out) {
        const std::optional<Pictures::Entry> e = pictures->find(texture);
        const std::vector<uint8_t> all = e ? pictures->read(*e) : std::vector<uint8_t>();
        if (all.empty()) return false;
        const uint32_t level = most >= 4 ? 0 : most >= 2 ? 1 : 2;
        const uint32_t w = e->w * kTimes >> level, h = e->h * kTimes >> level;
        out.w = int(w), out.h = int(h);
        out.pixels = unpack(&all[packed_bytes(e->w * kTimes, e->h * kTimes, level)], w, h, pictures->packing());
        return true;
    };
}

bool try_again(const std::string& path) {
    const std::shared_ptr<Pictures> pictures = Pictures::make(path, std::nullopt);
    return pictures && pictures->try_again();
}

static std::string space(uint64_t needed, const std::string& path) {
    std::error_code none;
    const auto free = std::filesystem::space(path_of(path).parent_path(), none).available;
    return "space " + std::to_string(needed) + " " + std::to_string(none ? 0 : free);
}

std::string no_room(const std::string& path) {
    const uint64_t wanted = kReserve + kWorthIt;
    std::error_code none;
    const uint64_t left = std::filesystem::file_size(path_of(path + ".new"), none);  // make_pictures() removes it
    const uint64_t needed = wanted - std::min(Pictures::outdated(path) + (none ? 0 : left), wanted);
    return storage_has(path, needed) ? "" : space(needed, path);
}

std::string make_pictures(disc::Partition& disc, const std::string& path, const std::string& version, const Limits& limits, std::atomic<unsigned>& progress, const std::function<bool()>& cancel) {
    const auto start = std::chrono::steady_clock::now();
    progress = 0;
    Pictures::remove(path + ".new");  // the app was closed while it was written: its place is needed now
    std::shared_ptr<Pictures> pictures = Pictures::make(path, std::nullopt);
    if (!pictures) return kNotWritten;
    // a driver that crashes would end the app at each start
    const std::string driver = own_driver();
    const int ended_driver = driver.empty() ? 0 : pictures->ended_by(driver);
    const bool own = takes_own_driver(*pictures);
    if (own) pictures->trying(driver);
    const std::string chip = Enlarger::chip();
    const std::pair<std::string, int> starts[] = {{chip, kEnded}, {"few pictures, " + chip, kEndedEarly}};
    for (const auto& [name, most] : starts) {
        const int ended = pictures->ended_by(name);
        if (ended < most) continue;
        for (const auto& s : starts) pictures->tried(s.first);
        pictures->failed(chip, true);
        LOG("[redraw] it ended %d times without getting on", ended);
        break;
    }
    for (const auto& s : starts) pictures->trying(s.first);
    auto tried = [&] {
        for (const auto& s : starts) pictures->tried(s.first);
    };
    const std::unique_ptr<Enlarger> enlarger = Enlarger::open();
    if (own) pictures->tried(driver);
    if (!enlarger || !(enlarger->reads_bc7() || enlarger->reads_astc())) {
        tried();
        pictures->failed(no_use_for(chip), true);
        LOG("[redraw] this graphics chip can't show them");
        return kChip;
    }
    std::string error;
    const std::string opening = "opening, " + chip, with_matrices = "matrices, " + chip;
    const int ended_opening = pictures->ended_by(opening);
    const bool matrices = !pictures->ended_by(with_matrices);
    bool began = false;
    if (ended_opening) LOG("[redraw] the app ended %d times while the graphics chip was tried", ended_opening);
    if (!matrices) LOG("[redraw] the app ended while cooperative matrices were tried: they are left out");
    if (ended_opening >= kOpenings) pictures->failed(chip, true);
    else if (!pictures->gave_up(chip)) {
        const auto begins = [&] {
            began = true;
            pictures->trying(opening);
            if (matrices) pictures->trying(with_matrices);
        };
        if (!enlarger->use_chip(error, matrices, begins, cancel) && !cancel()) pictures->failed(chip, error.empty());
        if (began && matrices) pictures->tried(with_matrices);
    }
    if (began || pictures->gave_up(chip)) pictures->tried(opening);
    if (cancel()) return tried(), "stopped";
    if (!enlarger->by_chip()) LOG("[redraw] the processor does it: %s", error.empty() ? "this graphics chip can't" : error.c_str());
    // The game may run on another driver than this one: what the file has is what that one could read (gx_renderer.cpp).
    const auto reads = [&](Packing p) { return p == Packing::BC7 ? enlarger->reads_bc7() : enlarger->reads_astc(); };
#ifdef __ANDROID__
    const bool astc = reads(Packing::ASTC);
#else
    const bool astc = false;
#endif
    const bool stays = reads(pictures->packing()) && (pictures->count() || !astc);
    const Packing packing = stays ? pictures->packing() : reads(Packing::BC7) && !astc ? Packing::BC7 : Packing::ASTC;
    if (pictures->packing() != packing) {
        const int ended[] = {pictures->ended_by(starts[0].first), pictures->ended_by(starts[1].first)};
        pictures.reset();  // the file begins anew
        pictures = Pictures::make(path, packing);
        if (!pictures) return kNotWritten;
        for (int i = 0; i < 2; i++)
            for (int n = 0; n < ended[i]; n++) pictures->trying(starts[i].first);
        if (!enlarger->by_chip()) pictures->failed(chip, error.empty());
        if (!matrices) pictures->trying(with_matrices);
        for (int n = 0; !own && n < ended_driver; n++) pictures->trying(driver);
        for (int n = 0; !began && !pictures->gave_up(chip) && n < ended_opening; n++) pictures->trying(opening);
    }

    // the title, the figures, the levels, what lies alone (effects, maps, windows, icons), the HOME menu
    std::vector<std::string> names = disc.names("lyt/", "");
    for (const auto& [start, end] : {std::pair{"a/", "-"}, {"map/", ".bin"}, {"", ".tpl"}, {"hbm/", ".bin"}}) {
        const std::vector<std::string> more = disc.names(start, end);
        names.insert(names.end(), more.begin(), more.end());
    }
    uint64_t all = 0, read = 0;
    for (const std::string& name : names) {
        uint64_t at;
        uint32_t size;
        if (disc.find(name, at, size)) all += size;
    }
    std::atomic<bool> failed = false, full = false, added = false;
    std::mutex error_mutex;
    auto fail = [&](std::string why) {
        const std::scoped_lock lock(error_mutex);
        if (!failed) error = std::move(why);
        failed = true;
    };
    auto stopped = [&] { return failed || full || cancel(); };
    Queue queue(2 * std::max(limits.jobs, 1u));
    Room room(limits.memory);
    std::vector<std::thread> workers;
    for (unsigned n = 0; n < std::max(limits.jobs, 1u); n++)
        workers.emplace_back([&] {
            for (Job j; queue.take(j);) {
                const uint64_t bytes = j.bytes;
                std::vector<uint8_t> levels;
                try {
                    if (!stopped()) {
                        if (j.enlarge(*enlarger, stopped)) levels = finish(j, packing, stopped);
                        else if (!stopped()) fail(kNoMemory);
                    }
                } catch (const Stopped&) {
                } catch (const std::bad_alloc&) {
                    levels = {};
                    fail(kNoMemory);
                }
                if (!levels.empty() && !storage_has(path, limits.reserve)) full = true;
                if (levels.empty() || stopped()) pictures->give_back(j.texture);
                else if (!pictures->add(j.texture, uint32_t(j.drawing.w - 2 * j.beside), uint32_t(j.drawing.h - 2 * j.above), levels, uint32_t(j.smaller.size()), kRules)) {
                    pictures->give_back(j.texture);
                    fail(kNotWritten);
                } else if (!j.ready() && !added.exchange(true)) pictures->tried(starts[0].first);
                j = {};
                room.give(bytes);
            }
        });
    std::map<uint64_t, size_t> seen;  // with so many smaller levels
    size_t failures = 0;  // in a row
    size_t made = 0, left_out = 0;
    size_t enlarged = 0;  // without those that need no network
    std::vector<std::string> unread;
    double texels = 0;
    try {
        for (const std::string& name : names) {
            if (stopped()) break;
            std::vector<uint8_t> file;
            if (!disc.file(name, file)) {
                LOG("[redraw] can't read %s", name.c_str());
                unread.push_back(name);
                continue;
            }
            const size_t size = file.size();
            std::vector<art::Bytes> all_pictures;
            if (name.starts_with("lyt/") || name.starts_with("map/") || name.starts_with("hbm/")) {
                std::vector<uint8_t> packed = std::move(file);
                std::string why;
                if (!wii::unpack_lz(packed, file, why)) {
                    LOG("[redraw] can't unpack %s: %s", name.c_str(), why.c_str());
                    continue;
                }
                all_pictures = art::packed_pictures(art::Bytes(file));
            } else all_pictures.emplace_back(file);
            uint32_t count = 0, n = 0;
            for (const art::Bytes& tpl : all_pictures) count += art::pictures(tpl);
            for (const art::Bytes& tpl : all_pictures)
                for (uint32_t i = 0; i < art::pictures(tpl) && !stopped(); i++, n++) {
                    progress = unsigned(9999 * (read + size * n / count) / std::max<uint64_t>(all, 1));
                    art::Picture p;
                    if (!art::picture(tpl, i, p) || shown_for(p.texture) != p.texture) continue;
                    const auto [known, first] = seen.try_emplace(p.texture, p.smaller.size());
                    if (!first && known->second >= p.smaller.size()) continue;
                    known->second = p.smaller.size();
                    if (const auto e = pictures->find(p.texture); e && e->smaller >= p.smaller.size() && e->rules >= changed_by(p.texture)) continue;
                    const bool soft = std::ranges::any_of(p.pixels, [](uint32_t v) { return v >> 24 && v >> 24 != 255; });
                    const Way* const way = way_of(p.texture, p.w, p.h);
                    if (soft && !way && !has_edges(p)) continue;
                    // one that the app died of, maybe, is drawn alone; if it does again, without the chip, and then it is left out
                    const int deaths = pictures->deaths(p.texture);
                    const bool by_chip = enlarger->by_chip() && deaths < kDeaths;
                    if (deaths >= 2 * kDeaths) {
                        left_out++;
                        continue;
                    }
                    const int beside = p.repeat_s && !way ? kRepeated : 0, above = p.repeat_t && !way ? kRepeated : 0;
                    Job j{p.texture, with_sides(p, beside, above), beside, above, {}, false, {}, {}, nullptr, 0, std::move(p.smaller), way};
                    const size_t size_of_it = j.drawing.texels.size();
                    j.bytes = room.take(deaths ? limits.memory : size_of_it * kBytesPerTexel * (soft ? 2 : 1) + (by_chip || j.way ? 0 : std::min(size_of_it, kPart) * kByProcessor));
                    if (stopped()) break;
                    if (!pictures->begin(j.texture)) {
                        fail(kNotWritten);
                        break;
                    }
                    if (const Head* const head = head_of(p.texture, p.w, p.h))
                        if (const auto large = picture_in(disc, file_of(*head), picture_of(*head))) j.icon = icon(*head, *large);
                    if (const Beside* const other = way ? redraw::beside(*way) : nullptr)
                        if (auto found = picture_in(disc, other->file, other->texture)) j.next_to_it = Drawing{found->w, found->h, std::move(found->pixels)};
                    if (j.ready()) {
                        // there is nothing to enlarge
                    } else if (soft) {
                        j.veil = veil_of(j.drawing);
                        j.mask = is_mask(j.drawing);
                        if (by_chip) j.veil->large = enlarger->run(j.veil->clean, j.veil->drawing);
                        for (uint32_t& t : j.drawing.texels)
                            if (t >> 24) t |= 0xFFu << 24;
                    } else if ((j.emblem = emblem_of(j.texture, j.drawing))) take_off(*j.emblem, j.drawing);
                    if (!j.ready() && !j.mask) {
                        touch_up(j.texture, j.drawing);
                        j.clean = cleaned(j.drawing, lies_on_ground(j.texture));
                        if (by_chip) j.large = enlarger->run(j.clean, j.drawing);
                    }
                    if (by_chip && ((!j.ready() && !j.mask && j.large.empty()) || (j.veil && j.veil->large.empty()))) {
                        // the chip can't do it any more, or not this one
                        room.give(j.bytes);
                        j.bytes = room.take(j.bytes + std::min(size_of_it, kPart) * kByProcessor);
                        if (++failures == kFailures) {
                            LOG("[redraw] the graphics chip fails: the processor goes on");
                            if (enlarged < kFailures) pictures->failed(chip);
                            enlarger->leave_chip();
                        }
                    } else if (by_chip && !j.ready()) failures = 0;
                    made++;
                    if (!j.ready() && ++enlarged == kSteady) pictures->tried(starts[1].first);
                    texels += double(p.w) * p.h;
                    queue.put(std::move(j));
                }
            read += size;
        }
    } catch (const std::bad_alloc&) {
        fail(kNoMemory);
    }
    queue.end();
    for (std::thread& w : workers) w.join();
    tried();
    LOG("[redraw] %zu pictures with %.1f million texels in %.1f s, %zu there now, %zu left out as the app closed%s", made, texels / 1e6,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), pictures->count(), left_out, full ? ", the storage is nearly full" : cancel() ? ", stopped" : "");
    if (failed) return error;
    if (cancel()) return "stopped";
    if (full) return space(limits.reserve + kWorthIt, path);
    if (!unread.empty()) {
        // A disc that is gone looks the same as a damaged one, as the system still has some of its files. But it isn't lost at the same
        // place again, while damaged files stay the same ones: they are left out after the second time.
        const std::string note = damaged(unread, version);
        if (unread.size() < names.size()) pictures->trying(note);
        if (pictures->ended_by(note) < 2) {
            LOG("[redraw] %zu files of the game can't be read", unread.size());
            return kUnread;
        }
    }
    const uint64_t size = pictures->size(), dead = pictures->dead();
    if (dead > size / kDeadPart && storage_has(path, size - dead + limits.reserve)) {
        pictures.reset();
        const bool done = Pictures::tidy(path, cancel);
        LOG("[redraw] %.0f MB of their file did not count any more: %s", double(dead) / 1e6, done ? "written again" : "it stays as it is");
        if (cancel()) return "stopped";
        pictures = Pictures::make(path, packing);
    }
    if (!pictures || !pictures->finish(all_of(version))) return kNotWritten;
    progress = 10000;
    return "";
}

}  // namespace redraw
