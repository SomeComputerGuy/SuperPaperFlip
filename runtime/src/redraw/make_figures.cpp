#include "make_figures.h"

#include <algorithm>
#include <chrono>
#include <set>

#include "../art/picture.h"
#include "../recomp/wii_program.h"
#include "../runtime.h"
#include "emblems.h"
#include "enlarge.h"
#include "figures.h"
#include "pixels.h"

namespace redraw {
namespace {

std::string done_mark(const std::string& path, const std::string& version) { return path + "." + version + ".done"; }

bool mark_done(const std::string& path, const std::string& version) {
    FILE* f = open_file(done_mark(path, version), "wb");
    if (!f) return false;
    const bool written = fwrite(&kVersion, sizeof kVersion, 1, f) == 1;
    return !fclose(f) && written;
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

// Jobs between two threads, few at a time: they are large.
class Queue {
public:
    void put(Job j) {
        std::unique_lock lock(mutex_);
        room_.wait(lock, [&] { return jobs_.size() < 4 || stopped_; });
        jobs_.push_back(std::move(j));
        filled_.notify_one();
    }
    bool take(Job& j) {
        std::unique_lock lock(mutex_);
        filled_.wait(lock, [&] { return !jobs_.empty() || stopped_; });
        if (jobs_.empty()) return false;
        j = std::move(jobs_.front());
        jobs_.pop_front();
        room_.notify_one();
        return true;
    }
    void stop() {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
        filled_.notify_all(), room_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable filled_, room_;
    std::deque<Job> jobs_;
    bool stopped_ = false;
};

}  // namespace

bool complete(const std::string& path, const std::string& version) {
    FILE* f = open_file(done_mark(path, version), "rb");
    if (!f) return false;
    uint32_t made_by = 0;
    const bool same = fread(&made_by, sizeof made_by, 1, f) == 1 && made_by == kVersion;
    fclose(f);
    return same;
}

std::string make_figures(disc::Partition& disc, const std::string& path, const std::string& version, std::atomic<unsigned>& progress, const std::function<bool()>& cancel) {
    const auto start = std::chrono::steady_clock::now();
    progress = 0;
    std::string error;
    const std::unique_ptr<Enlarger> enlarger = Enlarger::open(error);
    if (enlarger && !enlarger->reads_bc7() && !enlarger->reads_astc()) error = "the graphics chip reads neither BC7 nor ASTC";
    if (!error.empty()) {
        mark_done(path, version);
        return error;
    }
    const Packing packing = enlarger->reads_bc7() ? Packing::BC7 : Packing::ASTC;
    const std::shared_ptr<Figures> figures = Figures::make(path, packing);
    if (!figures) return "can't write " + path;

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
    std::atomic<bool> failed = false;
    std::mutex error_mutex;
    auto fail = [&](std::string why) {
        const std::scoped_lock lock(error_mutex);
        if (!failed) error = std::move(why);
        failed = true;
    };
    Queue queue;
    std::thread packer([&] {
        for (Job j; queue.take(j);) {
            if (failed) continue;
            const std::vector<uint8_t> levels = finish(j, packing);
            if (!levels.empty() && !figures->add(j.texture, uint32_t(j.drawing.w - 2 * j.beside), uint32_t(j.drawing.h - 2 * j.above), levels)) fail("can't write " + path + ": the storage is full?");
        }
    });
    std::set<uint64_t> seen;
    size_t made = 0;
    double texels = 0;
    for (const std::string& name : names) {
        if (cancel() || failed) break;
        std::vector<uint8_t> file;
        if (!disc.file(name, file)) {
            fail("can't read " + name);
            break;
        }
        const size_t size = file.size();
        std::vector<art::Bytes> all_pictures;
        if (name.starts_with("map/")) {
            std::vector<uint8_t> packed = std::move(file);
            std::string why;
            if (!wii::unpack_lz(packed, file, why)) {
                fail("can't unpack " + name + ": " + why);
                break;
            }
            all_pictures = art::packed_pictures(art::Bytes(file));
        } else all_pictures.emplace_back(file);
        uint32_t count = 0, n = 0;
        for (const art::Bytes& tpl : all_pictures) count += art::pictures(tpl);
        for (const art::Bytes& tpl : all_pictures)
            for (uint32_t i = 0; i < art::pictures(tpl) && !cancel() && !failed; i++, n++) {
                progress = unsigned(9999 * (read + size * n / count) / std::max<uint64_t>(all, 1));
                art::Picture p;
                if (!art::picture(tpl, i, p) || p.levels || !seen.insert(p.texture).second || figures->find(p.texture)) continue;
                // those that are partly transparent are light and smoke, not drawings
                if (std::ranges::any_of(p.pixels, [](uint32_t v) { return v >> 24 && v >> 24 != 255; })) continue;
                const int beside = p.repeat_s ? kRepeated : 0, above = p.repeat_t ? kRepeated : 0;
                Job j{p.texture, with_sides(p, beside, above), beside, above, {}, {}, nullptr};
                if ((j.emblem = emblem_of(j.texture, j.drawing))) take_off(*j.emblem, j.drawing);
                j.clean = cleaned(j.drawing);
                j.large = enlarger->run(j.clean, j.drawing);
                if (j.large.empty()) {
                    fail("the graphics chip failed");
                    break;
                }
                made++, texels += double(p.w) * p.h;
                queue.put(std::move(j));
            }
        read += size;
    }
    queue.stop();
    packer.join();
    LOG("[redraw] %zu drawings with %.1f million texels in %.1f s, %zu there now%s", made, texels / 1e6, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
        figures->count(), cancel() ? ", cancelled" : "");
    if (failed) return error;
    if (cancel()) return "cancelled";
    if (!mark_done(path, version)) return "can't write " + path;
    progress = 10000;
    return "";
}

}  // namespace redraw
