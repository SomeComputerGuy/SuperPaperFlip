#include "make_pictures.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <set>

#include "../art/picture.h"
#include "../recomp/wii_program.h"
#include "../runtime.h"
#include "emblems.h"
#include "enlarge.h"
#include "pictures.h"
#include "pixels.h"

namespace redraw {
namespace {

constexpr uint64_t kWorthIt = 200ull << 20;    // so much more storage than kReserve has to be free before it goes on
constexpr uint64_t kBytesPerTexel = 600;       // that a picture in work takes, measured
constexpr int kDeaths = 2;                     // so often the app may have died while a picture was drawn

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

// All levels of a drawing; empty: the graphics chip failed.
struct Job {
    uint64_t texture;
    Drawing drawing;
    int beside, above;  // texels that were added there on both sides
    std::vector<Color> clean, large;
    const Emblem* emblem;
    uint64_t bytes;  // of memory, taken from Room
};

std::vector<uint8_t> finish(Job& j, Packing packing) {
    correct_colors(j.large, j.clean, j.drawing);
    std::vector<uint8_t> edge;
    if (!j.emblem && !draw_known(j.texture, j.drawing, j.clean, j.large, edge)) draw_shapes(j.drawing, j.clean, j.large, edge);
    if (edge.empty()) edge = outline(j.drawing);
    if (edge.empty()) return {};
    if (j.emblem) put_on(*j.emblem, j.drawing, j.large, edge);
    int w = (j.drawing.w - 2 * j.beside) * kTimes, h = (j.drawing.h - 2 * j.above) * kTimes;
    std::vector<uint32_t> now(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t from = size_t(y + j.above * kTimes) * j.drawing.w * kTimes + x + j.beside * kTimes;
            uint32_t& to = now[size_t(y) * w + x];
            to = uint32_t(edge[from]) << 24;
            for (int c = 0; c < 3; c++) to |= uint32_t(j.large[from][c] + 0.5f) << 8 * c;
        }
    std::vector<uint8_t> out;
    out.reserve(packed_bytes(uint32_t(w), uint32_t(h), kLevels));
    for (uint32_t l = 0; l < kLevels; l++) {
        if (l) now = halved(now, w, h), w /= 2, h /= 2;
        pack(now, w, h, packing, out);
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

bool complete(const std::string& path, const std::string& version) {
    const std::shared_ptr<Pictures> pictures = Pictures::open(path);
    if (pictures && (pictures->finished(version) || (pictures->gave_up() && pictures->gave_up(Enlarger::chip())))) return true;
    return !storage_has(path, kReserve + kWorthIt);
}

std::string make_pictures(disc::Partition& disc, const std::string& path, const std::string& version, const Limits& limits, std::atomic<unsigned>& progress, const std::function<bool()>& cancel) {
    const auto start = std::chrono::steady_clock::now();
    progress = 0;
    std::string error;
    const std::unique_ptr<Enlarger> enlarger = Enlarger::open(error);
    if (!enlarger || !(enlarger->reads_bc7() || enlarger->reads_astc())) {
        if (const auto pictures = Pictures::make(path, std::nullopt)) pictures->failed(Enlarger::chip());
        return error.empty() ? "this graphics chip can't do it" : error;
    }
    const Packing packing = enlarger->reads_bc7() ? Packing::BC7 : Packing::ASTC;
    const std::shared_ptr<Pictures> pictures = Pictures::make(path, packing);
    if (!pictures) return "can't write their file";

    // the figures, the levels, then what lies alone: effects, maps, windows, icons
    std::vector<std::string> names = disc.names("a/", "-");
    for (const auto& [start, end] : {std::pair{"map/", ".bin"}, {"", ".tpl"}}) {
        const std::vector<std::string> more = disc.names(start, end);
        names.insert(names.end(), more.begin(), more.end());
    }
    uint64_t all = 0, read = 0;
    for (const std::string& name : names) {
        uint64_t at;
        uint32_t size;
        if (disc.find(name, at, size)) all += size;
    }
    std::atomic<bool> failed = false, full = false;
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
                if (!stopped()) levels = finish(j, packing);
                if (!levels.empty() && !storage_has(path, limits.reserve)) full = true;
                if (levels.empty() || stopped()) pictures->give_back(j.texture);
                else if (!pictures->add(j.texture, uint32_t(j.drawing.w - 2 * j.beside), uint32_t(j.drawing.h - 2 * j.above), levels)) {
                    pictures->give_back(j.texture);
                    fail("can't write their file");
                }
                j = {};
                room.give(bytes);
            }
        });
    std::set<uint64_t> seen;
    size_t made = 0, left_out = 0, unread = 0;
    double texels = 0;
    for (const std::string& name : names) {
        if (stopped()) break;
        std::vector<uint8_t> file;
        if (!disc.file(name, file)) {
            LOG("[redraw] can't read %s", name.c_str());
            unread++;  // the disc may be back the next time
            continue;
        }
        const size_t size = file.size();
        std::vector<art::Bytes> all_pictures;
        if (name.starts_with("map/")) {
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
                if (!art::picture(tpl, i, p) || p.levels || !seen.insert(p.texture).second || pictures->find(p.texture)) continue;
                // those that are partly transparent are light and smoke, not drawings
                if (std::ranges::any_of(p.pixels, [](uint32_t v) { return v >> 24 && v >> 24 != 255; })) continue;
                // one that the app died of, maybe, is drawn alone; if it does again, it is left out
                const int deaths = pictures->deaths(p.texture);
                if (deaths >= kDeaths) {
                    left_out++;
                    continue;
                }
                const int beside = p.repeat_s ? kRepeated : 0, above = p.repeat_t ? kRepeated : 0;
                Job j{p.texture, with_sides(p, beside, above), beside, above, {}, {}, nullptr, 0};
                j.bytes = room.take(deaths ? limits.memory : j.drawing.texels.size() * kBytesPerTexel);
                if (stopped()) break;
                if (!pictures->begin(j.texture)) {
                    fail("can't write their file");
                    break;
                }
                if ((j.emblem = emblem_of(j.texture, j.drawing))) take_off(*j.emblem, j.drawing);
                touch_up(j.texture, j.drawing);
                j.clean = cleaned(j.drawing);
                j.large = enlarger->run(j.clean, j.drawing);
                if (j.large.empty()) {
                    // The chip can't do it at all, or not this one, which is then left out like one that the app died of.
                    if (!made && !pictures->count()) pictures->give_back(j.texture), pictures->failed(Enlarger::chip());
                    fail("the graphics chip failed");
                    break;
                }
                made++, texels += double(p.w) * p.h;
                queue.put(std::move(j));
            }
        read += size;
    }
    queue.end();
    for (std::thread& w : workers) w.join();
    LOG("[redraw] %zu pictures with %.1f million texels in %.1f s, %zu there now, %zu left out as the app closed%s", made, texels / 1e6,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), pictures->count(), left_out, full ? ", the storage is nearly full" : cancel() ? ", stopped" : "");
    if (failed) return error;
    if (cancel()) return "stopped";
    if (full) return "the storage is nearly full";
    if (unread) return std::to_string(unread) + " files of the game can't be read";
    if (!pictures->finish(version)) return "can't write their file";
    progress = 10000;
    return "";
}

}  // namespace redraw
