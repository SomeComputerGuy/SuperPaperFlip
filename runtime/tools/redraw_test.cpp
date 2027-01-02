// The redrawing of the game's pictures (runtime/src/redraw), tried out with pictures of its own.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <random>

#include "../src/art/picture.h"
#include "../src/redraw/buttons.h"
#include "../src/redraw/changed.h"
#include "../src/redraw/enlarge.h"
#include "../src/redraw/even.h"
#include "../src/redraw/heads.h"
#include "../src/redraw/make_pictures.h"
#include "../src/redraw/models.h"
#include "../src/redraw/painted.h"
#include "../src/redraw/pictures.h"
#include "../src/redraw/rebuilt.h"
#include "../src/runtime.h"
#include "recomp_table.h"

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

using namespace redraw;

namespace {

int g_wrong = 0;
void check(bool right, const char* what) {
    if (!right) printf("WRONG: %s\n", what), g_wrong++;
}

std::vector<uint8_t> levels_of(uint32_t w, uint32_t h, unsigned seed) {
    std::mt19937 random(seed);
    std::vector<uint8_t> out(packed_bytes(w * kTimes, h * kTimes, kLevels));
    for (size_t b = 0; b < out.size(); b += 16)
        if (random() % 2)
            for (size_t i = 0; i < 16; i++) out[b + i] = uint8_t(random() | 1);
    return out;
}

// a file that ends at any byte: what was whole is there, and the rest can be made again
void half_files(const std::string& path) {
    const std::vector<uint8_t> first = levels_of(8, 8, 1), second = levels_of(4, 12, 2);
    std::filesystem::remove(path);
    size_t one = 0;
    {
        const auto p = Pictures::make(path, Packing::BC7);
        check(p && p->begin(1) && p->add(1, 8, 8, first), "a picture is written");
        one = std::filesystem::file_size(path);
        check(p->begin(2) && p->add(2, 4, 12, second) && p->finish("A"), "a second one is written");
    }
    std::ifstream in(path, std::ios::binary);
    const std::string all((std::istreambuf_iterator<char>(in)), {});
    bool right = true;
    for (size_t size = 0; size <= all.size(); size++) {
        std::ofstream(path, std::ios::binary | std::ios::trunc).write(all.data(), std::streamsize(size));
        if (const auto p = Pictures::open(path)) right &= p->find(1).has_value() == (size >= one) && p->finished("A") == (size == all.size());
        {
            const auto p = Pictures::make(path, Packing::BC7);
            if (!p) {
                right = false;
                break;
            }
            for (const uint64_t n : {1, 2})
                if (!p->find(n)) right &= p->add(n, n == 1 ? 8 : 4, n == 1 ? 8 : 12, n == 1 ? first : second);
        }
        const auto p = Pictures::open(path);
        right &= p && p->count() == 2;
        if (!right) break;
        const std::vector<uint8_t> a = p->read(*p->find(1)), b = p->read(*p->find(2));
        // blocks that show nothing come back as the chip's own block for that
        for (size_t i = 0; i < first.size(); i++) right &= a.size() == first.size() && (!first[i] || a[i] == first[i]);
        for (size_t i = 0; i < second.size(); i++) right &= b.size() == second.size() && (!second[i] || b[i] == second[i]);
    }
    check(right, "a file that was cut off goes on");
}

void outdated(const std::string& path) {
    Pictures::make(path, Packing::BC7).reset();
    check(!Pictures::outdated(path), "a file of this version is no old one");
    std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(4), f.put(1), f.close();  // the version
    check(Pictures::outdated(path) == std::filesystem::file_size(path), "one of another version is");
    Pictures::remove(path);
    check(!Pictures::outdated(path), "none is none");
}

void notes(const std::string& path) {
    std::filesystem::remove(path);
    for (int n = 0; n < 2; n++) {
        const auto p = Pictures::make(path, Packing::ASTC);
        check(p && p->deaths(5) == n && p->deaths(6) == 0, "a picture that was begun and not added counts");
        p->begin(5), p->begin(6), p->give_back(6);
    }
    {
        const auto p = Pictures::make(path, std::nullopt);
        check(p->deaths(5) == 2 && p->packing() == Packing::ASTC && !p->gave_up(), "the notes stay");
        p->add(5, 4, 4, levels_of(4, 4, 3)), p->finish("A"), p->failed("chip 1"), p->failed("chip 1"), p->failed("chip 2");
    }
    const auto p = Pictures::open(path);
    check(p && !p->deaths(5) && p->finished("A") && !p->finished("B") && p->gave_up("chip 1") && !p->gave_up("chip 2"), "what is done is known");
    const auto other = Pictures::make(path, Packing::BC7);
    check(other && !other->count() && !other->finished("A"), "another packing begins anew, for all versions of the game");
}

// the list beside the file: right, too old, of another file, cut off
void list(const std::string& path) {
    const std::vector<uint8_t> levels(packed_bytes(4 * kTimes, 4 * kTimes, kLevels), 7);
    const std::string beside = path + ".list", old = path + ".old";
    auto same = [&](size_t count) {
        const auto p = Pictures::open(path);
        if (!p || p->count() != count || p->deaths(9000) != 1 || !p->gave_up("chip")) return false;
        for (uint64_t n = 0; n < count; n++)
            if (const auto e = p->find(n); !e || p->read(*e) != levels) return false;
        return true;
    };
    Pictures::remove(path);
    {
        const auto p = Pictures::make(path, Packing::BC7);
        p->begin(9000), p->failed("chip", true);
        for (uint64_t n = 0; n < 600; n++) p->add(n, 4, 4, levels);
        check(std::filesystem::exists(beside), "the list is written on the way");
        check(same(600), "what is not in the list yet is found");
        std::filesystem::copy_file(beside, old);
    }
    check(same(600), "the list has everything");
    std::filesystem::rename(old, beside);
    check(same(600), "an old list is enough");
    std::filesystem::resize_file(beside, std::filesystem::file_size(beside) - 5);
    check(same(600), "a damaged list is left aside");
    { Pictures::make(path, Packing::BC7)->add(600, 4, 4, levels); }
    check(same(601), "it is written again");
    std::filesystem::copy_file(beside, old);
    Pictures::remove(path);
    check(!std::filesystem::exists(beside), "the list goes with the file");
    { const auto p = Pictures::make(path, Packing::BC7); p->begin(9000), p->failed("chip", true), p->add(0, 4, 4, levels); }
    std::filesystem::copy_file(old, beside, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(old);
    check(same(1), "the list of another file is left aside");
    {
        const uint64_t at = Pictures::open(path)->find(0)->at + (levels.size() / 16 + 7) / 8;
        std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(std::streamoff(at));
        f.write(std::string(16, '\0').data(), 16);
    }
    {
        const auto p = Pictures::open(path);
        const auto e = p->find(0);
        check(e && p->read(*e).empty(), "a picture with a hole after a power cut is not shown");
    }
    Pictures::remove(path);
}

// by which rules a picture was drawn, from the file and from its list; the later drawing counts
void rules(const std::string& path) {
    const std::vector<uint8_t> levels(packed_bytes(4 * kTimes, 4 * kTimes, kLevels), 7), later(levels.size(), 9);
    std::error_code none;
    const auto bytes = [&] { return std::filesystem::file_size(path, none); };
    auto right = [&] {
        const auto p = Pictures::open(path);
        const auto one = p->find(1), two = p->find(2);
        return p->count() == 3 && one && two && one->rules == 0 && two->rules == 3 && two->h == 4 && p->read(*one) == levels && p->read(*two) == later && p->deaths(5) == 1 && p->finished("all");
    };
    Pictures::remove(path);
    {
        const auto p = Pictures::make(path, Packing::BC7);
        p->add(1, 4, 4, levels), p->add(2, 4, 4, levels), p->add(3, 4, 4, levels), p->add(2, 4, 4, later, 0, 3), p->begin(5), p->finish("all");
    }
    check(std::filesystem::exists(path + ".list") && right(), "the list knows the rules");
    {
        const std::string other = path + "-levels";
        const auto p = Pictures::make(other, Packing::BC7);
        const std::vector<uint8_t> more(packed_bytes(4 * kTimes, 4 * kTimes, kLevels + 1), 5);
        p->add(1, 4, 4, more, 1, 1), p->begin(1), p->add(1, 4, 4, levels, 0, 1);
        const auto one = p->find(1);
        check(one && one->smaller == 1 && p->read(*one) == more && !p->deaths(1), "one with fewer smaller levels does not count instead");
        p->add(1, 4, 4, levels, 0, 2);
        check(p->find(1)->smaller == 0, "but one by newer rules does");
    }
    Pictures::remove(path + "-levels");
    {
        std::fstream list(path + ".list", std::ios::in | std::ios::out | std::ios::binary);
        const std::vector<char> nothing(32);  // a line of it
        list.seekp(-std::streamoff(nothing.size()), std::ios::end).write(nothing.data(), std::streamsize(nothing.size()));
    }
    check(right(), "a list with an empty part does not count");
    std::filesystem::remove(path + ".list");
    check(right(), "and so does the file");
    const uint64_t before = bytes(), dead = Pictures::open(path)->dead();
    check(!Pictures::tidy(path, [] { return true; }) && bytes() == before && !std::filesystem::exists(path + ".new") && right(), "a file that is not written again stays");
    check(Pictures::tidy(path, [] { return false; }) && bytes() < before && dead > before - bytes() && right() && std::filesystem::exists(path + ".list"), "one that is has only what counts");
    std::filesystem::remove(path + ".list");
    check(right(), "also without its list");
    Pictures::remove(path);
    const Changed& c = kChanged[std::size(kChanged) / 2];
    check(kRules && c.rules && changed_by(c.texture) == c.rules && !changed_by(c.texture + 1), "a picture that changed is found");
}

// a disc with files of two pictures each; `readable`: so many of them can be read
class Disc : public disc::Partition {
public:
    static constexpr int kFiles = 5, kSmaller = 2;  // the last picture has so many smaller levels
    int readable = kFiles, damaged = kFiles;  // from that one on, but not `sound`
    int sound = kFiles - 1;
    Disc() {
        for (int n = 0; n < kFiles; n++) parts_[uint64_t(n) << 20] = {"f_" + std::to_string(n) + ".tpl", uint32_t(contents(n).size())};
    }

protected:
    static std::vector<uint8_t> contents(int n) {
        std::vector<uint8_t> f;
        auto add = [&](uint32_t v, int bytes) {
            while (bytes--) f.push_back(uint8_t(v >> 8 * bytes));
        };
        constexpr uint32_t kSide = 16, kHead = 12 + 2 * 8, kImage = 36;
        for (const uint32_t v : {0x0020AF30u, 2u, 12u}) add(v, 4);
        for (uint32_t i = 0; i < 2; i++) add(kHead + i * kImage, 4), add(0, 4);
        for (uint32_t i = 0; i < 2; i++) {
            add(kSide, 2), add(kSide, 2), add(5, 4), add(kHead + 2 * kImage + i * 2 * kSide * kSide, 4);  // RGB5A3
            f.resize(f.size() + kImage - 12);
        }
        if (n == kFiles - 1) f[kHead + kImage + 34] = kSmaller;
        std::mt19937 random(unsigned(n + 1));
        for (uint32_t i = 0; i < 2 * kSide * kSide; i++)
            if (n % 2 && i >= kSide * kSide) add(i % kSide < kSide / 2 ? 0x7F0F : 0x300F + unsigned(n), 2);  // partly transparent
            else add(0x8000 | (i / 64 % 2 ? 0x7C00 : random() & 0x1F), 2);
        if (n == kFiles - 1) for (int i = 0; i < 8 * 8 + 4 * 4; i++) add(0xFFFF, 2);
        return f;
    }
    bool read_part(uint64_t start, const Part&, uint32_t from, uint32_t size, uint8_t* to) override {
        const std::vector<uint8_t> f = contents(int(start >> 20));
        std::copy_n(f.begin() + from, size, to);
        const int n = int(start >> 20);
        return (n < damaged || n == sound) && readable-- > 0;
    }
};

// the whole work, stopped in all ways
void work(const std::string& path) {
    std::filesystem::remove(path);
    std::atomic<unsigned> progress = 0;
    const Limits limits{64 << 20, 2, 0};
    const auto never = [] { return false; };
    const std::string chip = Enlarger::chip();
    auto count = [&] {
        const auto p = Pictures::open(path);
        return p ? p->count() : 0;
    };
    Disc disc;
    if (chip.empty()) {
        printf("no graphics chip here: only its absence is tried\n");
        check(!make_pictures(disc, path, "A", limits, progress, never).empty(), "without a chip there is a reason");
        check(done(path, "A"), "it is not asked again");
        return;
    }
    disc.readable = 1;
    check(!make_pictures(disc, path, "A", limits, progress, never).empty() && count() == 2 && !done(path, "A"), "a disc that can't be read any more is no finished one");
    for (const int n : {0, 0, 0, 2}) {
        disc.readable = n;
        check(!make_pictures(disc, path, "A", limits, progress, never).empty() && !done(path, "A"), "however often, as it may come back");
    }
    {
        const auto p = Pictures::open(path);
        check(p->count() == 4, "what could be read is there");
    }
    disc.readable = Disc::kFiles;
    check(!make_pictures(disc, path, "A", {limits.memory, limits.jobs, ~0ull}, progress, never).empty() && count() == 4, "it stops when the storage is full");
    // cancelled at the n-th time that it asks
    for (int stop = 1; stop < 40; stop += 3) {
        std::atomic<int> asked = 0;
        disc.readable = Disc::kFiles;
        const size_t before = count();
        const std::string why = make_pictures(disc, path, "B", limits, progress, [&] { return ++asked >= stop; });
        check(count() >= before && !why.empty() == !done(path, "B"), "what is there when it is stopped stays");
        if (why.empty()) break;
    }
    disc.readable = Disc::kFiles;
    check(make_pictures(disc, path, "A", limits, progress, never).empty() && count() == 2 * Disc::kFiles && progress == 10000 && done(path, "A"), "then it goes on to the end");
    const auto p = Pictures::open(path);
    Disc whole;
    for (int n = 0; n < Disc::kFiles; n++) {
        std::vector<uint8_t> f;
        art::Picture picture;
        check(whole.file("f_" + std::to_string(n) + ".tpl", f), "the made-up file is right");
        for (uint32_t i = 0; i < 2; i++) {
            check(art::picture(art::Bytes(f), i, picture), "the made-up file is right");
            const auto e = p->find(picture.texture);
            const uint32_t smaller = n == Disc::kFiles - 1 && i ? Disc::kSmaller : 0;
            check(picture.smaller.size() == smaller && (!smaller || (picture.smaller[1].size() == 4 * 4 && picture.smaller[1][15] == ~0u)), "smaller levels are read");
            check(e && !p->deaths(picture.texture) && e->smaller == smaller && p->read(*e).size() == packed_bytes(e->w * kTimes, e->h * kTimes, kLevels + smaller), "each picture is there");
        }
    }
}

// a damaged file, and a driver that ends the app
void faults(const std::string& path) {
    const std::string chip = Enlarger::chip();
    if (chip.empty()) return;
    std::atomic<unsigned> progress = 0;
    const Limits limits{64 << 20, 2, 0};
    const auto never = [] { return false; };
    Pictures::remove(path);
    Disc disc;
    disc.damaged = 1, disc.readable = 1000;
    check(!make_pictures(disc, path, "A", limits, progress, never).empty() && !done(path, "A"), "damaged files are told");
    check(make_pictures(disc, path, "A", limits, progress, never).empty() && done(path, "A"), "the second time they are left out");
    check(Pictures::open(path)->count() == 2 * 2, "the others are there");
    Pictures::remove(path);
    for (const int n : {1, 3, 2, 0}) {
        disc.damaged = n;
        check(!make_pictures(disc, path, "A", limits, progress, never).empty() && !done(path, "A"), "lost at another place each time, with its last file still in memory, it is a disc that is gone");
    }
    disc.damaged = Disc::kFiles;
    check(make_pictures(disc, path, "A", limits, progress, never).empty() && Pictures::open(path)->count() == 2 * Disc::kFiles, "when it is back, nothing is left out");
    Pictures::remove(path);
    disc.damaged = 1;
    disc.sound = -1;
    check(!make_pictures(disc, path, "A", limits, progress, never).empty() && !done(path, "A"), "an image that is cut off may be a disc that is gone");
    check(make_pictures(disc, path, "A", limits, progress, never).empty() && done(path, "A") && Pictures::open(path)->count() == 2, "but not twice at the same file");
    Pictures::remove(path);
    disc.damaged = Disc::kFiles;
    for (int n = 0; n < 5; n++) {
        check(!done(path, "A"), "it may have been something else");
        try_again(path);
        const auto p = Pictures::make(path, std::nullopt);
        check(p->ended_by(chip) == n && p->deaths(7) == n, "each end is counted, whatever the player wants");
        p->trying(chip), p->begin(7);
    }
    const auto all_there = [&] { return make_pictures(disc, path, "A", limits, progress, never).empty() && done(path, "A") && Pictures::open(path)->count() == 2 * Disc::kFiles; };
    check(all_there() && Pictures::open(path)->gave_up(chip), "where the driver ends the app, the processor draws them all");
    check(!Pictures::open(path)->ended_by(chip), "a whole run leaves no note");
    // as good as the chip's: a driver that fails at once, against none that does
    const std::string other = path + "-chip";
    Pictures::remove(other);
    check(make_pictures(disc, other, "A", limits, progress, never).empty() && !Pictures::open(other)->gave_up(chip), "here the chip draws them");
    Pictures::remove(path);
    for (int n = 0; n < 2; n++) check(Pictures::make(path, Pictures::open(other)->packing())->trying("opening, " + chip), "it ended as the chip was tried");
    check(all_there() && Pictures::open(path)->gave_up(chip) && !Pictures::open(path)->ended_by("opening, " + chip), "after the second time the processor does it");
    {
        const auto by_processor = Pictures::open(path), by_chip = Pictures::open(other);
        size_t same = 0, bytes = 0;
        for (const uint64_t texture : by_chip->textures()) {
            const auto a = by_processor->find(texture), b = by_chip->find(texture);
            check(a && b && a->w == b->w && a->h == b->h && a->smaller == b->smaller, "both have the same pictures");
            if (!a || !b) continue;
            const std::vector<uint8_t> x = by_processor->read(*a), y = by_chip->read(*b);
            check(!x.empty() && x.size() == y.size(), "of the same size");
            for (size_t i = 0; i < std::min(x.size(), y.size()); i++) same += x[i] == y[i], bytes++;
        }
        printf("processor and chip: %zu of %zu packed bytes are the same\n", same, bytes);
    }
    Pictures::remove(other);
    Pictures::remove(path);
    {
        const auto p = Pictures::make(path, std::nullopt);
        for (const int n : {0, 1}) {
            std::vector<uint8_t> f;
            art::Picture picture;
            check(disc.file("f_" + std::to_string(n) + ".tpl", f) && art::picture(art::Bytes(f), 0, picture), "the made-up file is right");
            for (int times = 0; times < (n ? 4 : 2); times++) p->begin(picture.texture);
        }
    }
    check(make_pictures(disc, path, "A", limits, progress, never).empty() && Pictures::open(path)->count() == 2 * Disc::kFiles - 1, "a picture that the app died of without the chip, too, is left out, no others");
}

// `specks` of 2 x 2 texels in another colour: no simple shape, however many
void specks(int size, int specks) {
    std::mt19937 random(7);
    Drawing d{size, size, std::vector<uint32_t>(size_t(size) * size, 0xFF2030C0)};
    for (int n = 0; n < specks; n++) {
        const int x = int(random() % unsigned(size - 1)), y = int(random() % unsigned(size - 1));
        for (int i = 0; i < 4; i++) d.texels[size_t(y + i / 2) * size + x + i % 2] = 0xFFF0F0F0;
    }
    const std::vector<Color> clean = cleaned(d);
    std::vector<Color> large(clean.size() * kTimes * kTimes);
    for (size_t i = 0; i < large.size(); i++) large[i] = clean[i / (size_t(size) * kTimes) / kTimes * size + i % (size_t(size) * kTimes) / kTimes];
    std::vector<uint8_t> edge;
    const auto start = std::chrono::steady_clock::now();
    draw_shapes(d, clean, large, edge);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    printf("%d specks in %d x %d: %.2f s\n", specks, size, size, took);
    check(took < 20, "a picture takes too long");
}

}  // namespace

// What is seen of a drawing of `color` in the places that `drawn` names, and how much of it is there, in texels.
std::pair<Color, double> shapes(int w, int h, uint32_t color, const std::function<bool(int, int)>& drawn) {
    Drawing d{w, h, std::vector<uint32_t>(size_t(w) * h)};
    for (int i = 0; i < w * h; i++)
        if (drawn(i % w, i / w)) d.texels[size_t(i)] = 0xFF000000 | color;
    const std::vector<Color> clean = cleaned(d);
    std::vector<Color> large(clean.size() * kTimes * kTimes);
    const int wide = w * kTimes;
    for (size_t i = 0; i < large.size(); i++) large[i] = clean[i / size_t(wide) / kTimes * w + i % size_t(wide) / kTimes];
    std::vector<uint8_t> edge;
    draw_shapes(d, clean, large, edge);
    if (edge.empty()) edge = outline(d);
    double there = 0;
    for (const uint8_t e : edge) there += e / 255.0 / (kTimes * kTimes);
    return {large[size_t(h / 2 * kTimes) * wide + w / 2 * kTimes], there};
}

void shapes() {
    const auto [white, disc] = shapes(640, 480, 0xFFFFFF, [](int x, int y) { return std::hypot(x - 320, y - 240) < 200; });
    check(std::ranges::all_of(white, [](float c) { return std::abs(c - 255) < 0.01f; }), "a large white shape is white");
    check(std::abs(disc / (200 * 200 * std::numbers::pi) - 1) < 0.01, "and as large as it was");
    {
        // a yellow ring with a few dark texels at its edge, as a/e_kozun- has it
        Drawing d{24, 24, std::vector<uint32_t>(24 * 24)};
        for (int i = 0; i < 24 * 24; i++) {
            const double far = std::hypot(i % 24 - 11.5, i / 24 - 11.5);
            if (far > 4 && far < 8.5) d.texels[size_t(i)] = far > 8 && i % 3 ? 0xFF000000 : 0xFF08FFFF;
        }
        const std::vector<Color> clean = cleaned(d);
        bool same = true;
        for (size_t i = 0; i < clean.size(); i++) same &= d.texels[i] != 0xFF08FFFF || difference(clean[i], {255, 255, 8}) < 1;
        check(same, "a figure's own colour is not taken for the one that it lies on");
    }
    {
        // a box of three colours with a slanted stem, on black, as wicon.tpl 236 has it
        Drawing d{40, 40, std::vector<uint32_t>(40 * 40)};
        for (int y = 2; y < 38; y++)
            for (int x = 4; x < 36; x++) {
                const bool box = y > 14 && y < 36 && x > 6 && x < 33;
                d.texels[size_t(y) * 40 + x] = 0xFF000000 | (box ? x + y < 42 ? 0x20C0FF : x > y ? 0x2020F0 : 0xC020C0 : 0);
            }
        std::vector<size_t> stem;
        for (int y = 4; y < 13; y++)
            for (const int x : {26 - y, 27 - y}) stem.push_back(size_t(y) * 40 + x), d.texels[stem.back()] = 0xFF30A020;
        const std::vector<Color> clean = cleaned(d);
        std::vector<Color> large(clean.size() * kTimes * kTimes);
        for (size_t i = 0; i < large.size(); i++) large[i] = clean[i / (40 * kTimes) / kTimes * 40 + i % (40 * kTimes) / kTimes];
        std::vector<uint8_t> edge;
        draw_shapes(d, clean, large, edge);
        int green = 0;
        for (const size_t i : stem) {
            const Color& c = large[(i / 40 * kTimes + kTimes / 2) * 40 * kTimes + i % 40 * kTimes + kTimes / 2];
            green += c[1] > c[0] + 40 && c[1] > c[2] + 40;
        }
        check(green * 3 > int(stem.size()) * 2, "a small part in a colour of its own stays");
    }
    {
        // a heart in borders of its own form, with a highlight at the side, as wicon.tpl 60 has it
        constexpr int kSize = 40, kWide = kSize * kTimes;
        Drawing d{kSize, kSize, std::vector<uint32_t>(kSize * kSize)};
        auto heart = [](double x, double y, double size) {
            x = (x - 19.5) / size, y = (17 - y) / size;
            return std::pow(x * x + y * y - 1, 3) < x * x * y * y * y;
        };
        for (int y = 0; y < kSize; y++)
            for (int x = 0; x < kSize; x++) {
                const bool bar = x >= 29 && x < 32 && y >= 11 && y < 22, hole = heart((x - 14.5) * 4 + 19.5, (y - 15) * 4 + 17, 11);
                if (heart(x, y, 16)) d.texels[size_t(y) * kSize + x] = 0xFF000000 | (bar ? 0xFFFFFF : !heart(x, y, 13.5) ? 0x208888 : !heart(x, y, 10.5) || hole ? 0x3090FF : 0x2020FF);
            }
        const std::vector<Color> clean = cleaned(d);
        std::vector<Color> large(clean.size() * kTimes * kTimes);
        for (size_t i = 0; i < large.size(); i++) large[i] = enlarged(clean, kSize, kSize, kTimes, int(i % kWide), int(i / kWide));
        std::vector<uint8_t> edge;
        int white = 0;
        if (draw_shapes(d, clean, large, edge))
            for (size_t i = 0; i < large.size(); i++) white += large[i][1] > 200 && large[i][2] > 200 && i % kWide < 26 * kTimes && d.texels[i / kWide / kTimes * kSize + i % kWide / kTimes] >> 31;
        check(white < 5, "no colour is drawn where the drawing doesn't have it");
    }
    {
        // a black oval with a yellow box in it, a white line and a hole, as small as a picture of the game: found again from its texels
        constexpr int kSmall = 32, kLarge = kSmall * kTimes;
        const std::vector<uint32_t> drawn = paint(kSmall, kSmall, "E 16 15.5 12.25 11 0 f 000000ff P 0 4 10 9 22 9 22 15 10 15 f ffd000ff S 1.5 1 9 19.5 19 19.5 f ffffffff E 22.5 20 2 2 0 -");
        Drawing d{kSmall, kSmall, {}};
        for (int y = 0; y < kSmall; y++)
            for (int x = 0; x < kSmall; x++) {
                uint32_t sum[4]{};
                for (int i = 0; i < kTimes * kTimes; i++) {
                    const uint32_t t = drawn[size_t(y * kTimes + i / kTimes) * kLarge + size_t(x * kTimes + i % kTimes)];
                    for (int c = 0; c < 3; c++) sum[c] += (t >> 8 * c & 255) * (t >> 24);
                    sum[3] += t >> 24;
                }
                uint32_t t = (sum[3] + 8) / 16 << 24;
                for (int c = 0; c < 3; c++) t |= (sum[3] ? (sum[c] + sum[3] / 2) / sum[3] : 0) << 8 * c;
                d.texels.push_back(t);
            }
        const auto apart = [&](const std::vector<uint32_t>& made) {  // in percent
            double sum = 0;
            for (size_t i = 0; i < drawn.size() && made.size() == drawn.size(); i++) {
                sum += std::abs(double(made[i] >> 24) - double(drawn[i] >> 24));
                for (int c = 0; c < 24; c += 8) sum += std::abs(double((made[i] >> c & 255) * (made[i] >> 24)) - double((drawn[i] >> c & 255) * (drawn[i] >> 24))) / 255;
            }
            return made.size() == drawn.size() ? sum / double(4 * drawn.size()) / 2.55 : 100;
        };
        for (const Look& look : {Look{}, Look{20, 2, 0}, Look{20, 2, 0, 0.02}}) {
            const std::vector<Layer> layers = find_shapes(d, look);
            const double off = apart(paint(kSmall, kSmall, text(layers, kSmall, kSmall).c_str()));
            check(layers.size() == 4 && off < 0.5, "simple shapes are found from their texels");
        }
        check(apart(even_colors(d, 0.5f)) < 1.5, "even colours keep their sharp edges");
        check(find_shapes({8, 8, std::vector<uint32_t>(64, 0xFF336699)}, {}).size() == 1 && even_colors({8, 8, std::vector<uint32_t>(64, 0xFF336699)}, 0.5f)[500] == 0xFF336699, "a picture of one colour stays that");
        check(measure({8, 8, std::vector<uint32_t>(64)}, Model::Key).empty() && measure(d, Model::Intelligent).empty(), "what is not there is not found");
        // two rings: middle and size of each
        const std::vector<uint32_t> ring = paint(kSmall, kSmall, "E 16 16 13 13 0 f 2040c0ff E 16.5 16 9 9 0 -");
        d.texels.clear();
        for (int y = 0; y < kSmall; y++)
            for (int x = 0; x < kSmall; x++) {
                uint32_t sum = 0;
                for (int i = 0; i < kTimes * kTimes; i++) sum += ring[size_t(y * kTimes + i / kTimes) * kLarge + size_t(x * kTimes + i % kTimes)] >> 24;
                d.texels.push_back((sum + 8) / 16 << 24 | 0xC04020);
            }
        const std::vector<Layer> found = measure(d, Model::Ring);
        check(found.size() == 2 && std::abs(found[0].form.p[2] - 13) < 0.3 && std::abs(found[1].form.p[0] - 16.5) < 0.15 && found[1].filling.kind == '-', "a ring is measured");
        const Way* const way = way_of(0x455F20E1735F7961, 56, 56);
        const Way* const squares = way_of(0x025256042FAE45BA, 16, 16);
        const std::vector<uint32_t> square = squares ? rebuilt(*squares, {16, 16, std::vector<uint32_t>(256, 0xFF336699)}, nullptr) : std::vector<uint32_t>();
        const Way* const plain = way_of(0xD28E6B2B3CB4C33F, 152, 56);
        Drawing bar_in{152, 56, std::vector<uint32_t>(152 * 56)};
        for (int y = 8; y < 48; y++)
            for (int x = 6; x < 147; x++) bar_in.texels[size_t(y) * 152 + x] = 0xFFFFFFFF;
        const std::vector<uint32_t> bar = plain ? rebuilt(*plain, bar_in, nullptr) : std::vector<uint32_t>();
        check(square.size() == 4096 && square[700] == 0xFF336699 && bar.size() == 152 * 56 * 16 && bar[size_t(28 * 4) * 608 + 304] == 0xFFFFFFFF && !(bar[0] >> 24), "squares stay squares, a plain bar is measured");
        const Way* const shaded = way_of(0x12F7D689C2CF0773, 32, 32);
        Drawing shades{32, 32, {}};  // three columns of shades, then another colour
        for (int i = 0; i < 32 * 32; i++) shades.texels.push_back(i % 32 < 8 ? 0xFF404040 : i % 32 < 16 ? 0xFF505050 : 0xFFC0C0C0);
        const std::vector<uint32_t> flowing = shaded ? rebuilt(*shaded, shades, nullptr) : std::vector<uint32_t>();
        const auto grey = [&](int x) { return int(flowing[size_t(50 * 32 * kTimes + x)] & 255); };
        check(flowing.size() == 128 * 128 && grey(29) == 0x40 && grey(31) > 0x40 && grey(32) > grey(31) && grey(32) < 0x50 && grey(63) == 0x50 && grey(64) == 0xC0, "shades go over into each other, colours do not");
        for (const uint64_t texture : {0xD28E6B2B3CB4C33Full, 0x60BF1C62E6833E23ull}) {  // one way each
            const int wide = texture == 0x60BF1C62E6833E23 ? 48 : 152;
            const Way* const way = way_of(texture, wide, 56);
            Drawing box{wide, 56, std::vector<uint32_t>(size_t(wide) * 56)};
            for (int y = 10; y < 40; y++)
                for (int x = 10; x < 38; x++) box.texels[size_t(y) * wide + x] = 0xFFFFFFFF;
            int asked = 0;
            bool gave_up = false;
            try {
                if (way) rebuilt(*way, box, nullptr, [&] { return ++asked == 3; });
            } catch (const Stopped&) { gave_up = true; }
            check(gave_up && asked == 3, "a picture in work is given up at once");
        }
        check(way && !way_of(0x455F20E1735F7961, 56, 48) && !way_of(1, 56, 56) && !beside(*way), "a picture that is rebuilt is known by its name and size");
        // white along the lower edge, green beside what is empty at the upper one: that is nearer than the other side
        const std::vector<uint32_t> strip = paint(8, 8, " P 0 4 0 6 8 6 8 8 0 8 f ffffffff P 0 4 0 1 8 1 8 3 0 3 f 00ff00ff");
        check((strip[16] & 0xFFFFFF) == 0x00FF00 && !(strip[16] >> 24), "what is empty has the colour beside it in the picture");
        // a white box at the right edge: what is empty at the left one is next to it where the picture repeats
        const std::vector<uint32_t> box = paint(16, 16, "P 0 4 12 4 16 4 16 12 12 12 f ffffffff ");
        check(box[size_t(32) * 64 + 63] == 0xFFFFFFFF && box[size_t(32) * 64] == 0x00FFFFFF, "an empty edge has the colour of the other side");
        std::vector<Color> logo(size_t(360) * 184 * 16, Color{9, 9, 9});
        cardboard(0xA12EEC40894A28DA, 360, 184, logo);
        const auto row = [&](float y) {
            int turns = 0;
            for (size_t x = 60 * 4, at = size_t(y * 4) * 360 * 4; x < 300 * 4; x++) turns += logo[at + x - 1][0] < 125 && logo[at + x][0] >= 125;
            return turns;
        };
        check(row(147) == 29 && row(148.25f) == 58 && logo[size_t(146) * 4 * 1440 + 400][0] == 9 && logo[size_t(150) * 4 * 1440 + 400][0] == 9, "the logo stands on corrugated cardboard");
        std::vector<uint8_t> packed;
        pack(box, 64, 64, Packing::BC7, packed);
        const std::vector<uint32_t> bc7 = unpack(packed.data(), 64, 64, Packing::BC7);
        packed.clear();
        pack(box, 64, 64, Packing::ASTC, packed);
        check(bc7[size_t(32) * 64 + 63] == 0xFFFFFFFF && bc7[size_t(32) * 64] >> 24 == 0 && unpack(packed.data(), 64, 64, Packing::ASTC)[size_t(32) * 64 + 63] == 0xFFFFFFFF, "packed blocks are read back");
    }
    {
        // an icon from a larger picture, here a green disc: with a rim of its own colour
        const Head* const head = head_of(0xEEA6463EEF60D231, 40, 40);
        check(head && !head_of(0xEEA6463EEF60D231, 40, 48) && !head_of(1, 40, 40), "an icon with a head is known by its name and size");
        art::Picture from;
        from.w = 168, from.h = 156;
        for (int y = 0; y < from.h; y++)
            for (int x = 0; x < from.w; x++) from.pixels.push_back(std::hypot(x - 84, y - 78) < 60 ? 0xFF00FF00 : 0);
        if (head) {
            const std::vector<uint32_t> made = icon(*head, from);
            auto at = [&](int x) { return made[size_t(78) * 40 * kTimes + x]; };
            check(made.size() == size_t(160 * 160) && at(85) == 0xFF00FF00 && at(85 + 39) == 0xFF00FF00, "the head is in its place");
            check(at(85 + 45) == 0xFF102131 && at(85 - 45) == 0xFF102131 && !(at(85 + 52) >> 24), "the rim is around it");
            from.w = 156, from.h = 168;
            check(icon(*head, from).empty(), "another picture is refused");
        }
    }
    check(shapes(16, 16, 0x2080FF, [](int, int y) { return y % 4 == 0; }).second == 64, "stripes of one texel stay whole");
    check(shapes(32, 32, 0x2080FF, [](int x, int y) { return x % 8 && y % 8; }).second == 28 * 28, "tiles stay boxes");
}

// what a picture's form is told from
void drawn_rules() {
    auto cut_disc = [](double far, int in) {  // a soft disc whose first line is cut away
        Drawing d{64, 64, std::vector<uint32_t>(64 * 64)};
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                const double a = std::clamp(far - std::hypot(x - 31.5, y + in - 31.5) + 0.5, 0.0, 1.0);
                d.texels[size_t(y) * 64 + x] = uint32_t(255 * a) << 24;
            }
        return d;
    };
    Drawing disc = cut_disc(28, 4);
    const Drawing before = disc;
    round_off(disc);
    const auto top = [&](int i) { return int(disc.texels[size_t(i)] >> 24); };
    check(top(31) > top(27) && top(27) > top(24) && std::abs(top(31) - top(32)) < 3, "a cut disc has its bow");
    int changed = 0;
    for (size_t i = 64; i < disc.texels.size(); i++) changed += disc.texels[i] != before.texels[i];
    check(!changed, "only its first line is drawn");

    Drawing soft = cut_disc(27.6, 4);
    const Drawing right = soft;
    round_off(soft);
    check(soft.texels == right.texels, "a disc whose first line is still soft stays as it is");

    Drawing sky{64, 64, std::vector<uint32_t>(64 * 64, 0xFF804020)};
    for (const int x : {30, 34}) sky.texels[size_t(x)] = 0;  // the points of a star that is cut out of it
    const Drawing whole = sky;
    round_off(sky);
    check(sky.texels == whole.texels, "a short piece between two holes does not bend a whole edge");

    Drawing ghost = cut_disc(28, 4);
    for (uint32_t& t : ghost.texels) t = (t >> 24) * 3 / 4 << 24;
    const Drawing cut = ghost;
    round_off(ghost);
    check(ghost.texels != cut.texels && std::ranges::none_of(ghost.texels, [](uint32_t t) { return t >> 24 > 255 * 3 / 4; }), "a cut disc that one can see through has its bow, too, and no solid edge");

    Drawing outlined = cut_disc(28, 4);
    for (size_t i = 64; i < outlined.texels.size(); i++) outlined.texels[i] = (outlined.texels[i] >> 24) / 2 << 24;
    round_off(outlined);
    check(outlined.texels[32] >> 24 > 240, "a solid line around what one can see through stays solid");

    // boxes whose blocks have a mixture of the colours around it
    auto boxes = [](const std::function<uint32_t(int, int)>& color, int x, int y) {
        Drawing d{32, 32, std::vector<uint32_t>(32 * 32)};
        for (int i = 0; i < 32 * 32; i++) d.texels[size_t(i)] = 0xFF000000 | color(i % 32, i / 32);
        std::vector<Color> clean;
        for (const uint32_t t : d.texels) clean.push_back({float(t & 255), float(t >> 8 & 255), float(t >> 16 & 255)});
        std::vector<Color> large(clean.size() * kTimes * kTimes);
        std::vector<uint8_t> edge;
        if (!draw_shapes(d, clean, large, edge)) return Color{-1, -1, -1};
        return large[size_t(y * kTimes + 1) * 32 * kTimes + size_t(x) * kTimes + 1];
    };
    constexpr uint32_t kGround = 0x5040D0, kLine = 0x9070F0, kBand = 0x502AAE, kSpot = 0x7058E0;
    // two lines run up to a band, the spot lies between them beside it
    const auto tartan = [](int x, int y) -> uint32_t { return x >= 16 ? kBand : (y >= 9 && y < 12) || (y >= 14 && y < 17) ? kLine : x == 15 && (y == 12 || y == 13) ? kSpot : kGround; };
    const Color between = boxes(tartan, 15, 12);
    check(difference(between, {0xD0, 0x40, 0x50}) < 3, "a spot between two lines becomes ground, not a bar");
    // a line of a shade along a whole box
    const auto shade = [](int x, int y) -> uint32_t { return x < 4 || x >= 28 || y < 7 || y >= 24 ? 0 : y == 7 ? 0x1E009F : 0x3000FF; };
    const Color line = boxes(shade, 16, 7);
    check(line[0] > 140 && line[0] < 215, "a line of a shade stays");
}

// what the network lost comes back from the drawing
void lost_lines() {
    constexpr int kSize = 32;
    constexpr Color kPaper{200, 180, 90}, kDots{120, 60, 40};
    const auto level = [](int x, int y) { return size_t(y * kTimes + 1) * kSize * kTimes + size_t(x) * kTimes + 1; };
    const auto pattern = [](int x, int y) { return x >= 8 && x < 20 && y >= 8 && y < 20 && (x / 2 + y / 2) % 2; };
    const Drawing d{kSize, kSize, std::vector<uint32_t>(kSize * kSize, 0xFF000000)};
    std::vector<Color> clean(d.texels.size(), kPaper);
    for (int i = 0; i < kSize * kSize; i++)
        if (pattern(i % kSize, i / kSize)) clean[size_t(i)] = kDots;
    std::vector<Color> large(clean.size() * kTimes * kTimes, kPaper);
    bring_back(d, clean, large);
    float dots = 0, paper = 0;
    for (int i = 0; i < 144; i++) (pattern(8 + i % 12, 8 + i / 12) ? dots : paper) += large[level(8 + i % 12, 8 + i / 12)][0] / 72;
    check(paper - dots > 50, "a pattern that the network left out comes back");
    check(large[level(28, 28)] == kPaper, "the rest stays as the network drew it");
}

// drawn with empty texels beside it: the network lets their colour into the last ones
void lost_rim() {
    constexpr int kSize = 16;
    constexpr Color kPaper{200, 180, 90}, kNone{0, 0, 0};
    Drawing d{kSize, kSize, std::vector<uint32_t>(kSize * kSize)};
    for (int i = 0; i < kSize * kSize; i++)
        if (i % kSize < 8) d.texels[size_t(i)] = 0xFF5AB4C8;
    const auto place = [](int x, int y) { return size_t(y) * kSize * kTimes + size_t(x); };
    std::vector<Color> large(d.texels.size() * kTimes * kTimes, kPaper);
    std::vector<uint8_t> edge(large.size());
    for (int y = 0; y < kSize * kTimes; y++)
        for (int x = 0; x < kSize * kTimes; x++) {
            edge[place(x, y)] = x < 8 * kTimes + 2 ? 255 : 0;
            if (x >= 8 * kTimes - 2) large[place(x, y)] = kNone;
        }
    const std::vector<Color> before = large;
    fill_edge(d, edge, large);
    check(difference(large[place(8 * kTimes - 1, 20)], kPaper) < 1 && difference(large[place(8 * kTimes + 1, 20)], kPaper) < 1, "a rim that the network darkened has the drawing's colour");
    check(large[place(2, 20)] == before[place(2, 20)], "what lies inside stays");
    large = before;
    for (int y = 0; y < kSize * kTimes; y++)
        for (int x = 8 * kTimes - 2; x < 8 * kTimes + 2; x++) large[place(x, y)] = kPaper;
    const std::vector<Color> right = large;
    fill_edge(d, edge, large);
    check(large == right, "a rim that is right stays as it is");
}

void button_pictures() {
    using namespace redraw::buttons;
    constexpr uint64_t kA = 0x42BCA1C8AB4B3DFB;  // 48 x 48
    check(known(kA, 48, 48) && !known(kA, 48, 40) && !known(1, 48, 48), "the game's pictures of buttons are known by name and size");
    check(picture(kA).empty(), "without a controller the game shows its own");
    use({"A", "B", "X"});
    const uint32_t before = version();
    use({"A", "B", "X"});
    const std::vector<uint32_t> x = picture(kA);
    check(version() == before && x.size() == 192 * 192 + 96 * 96 + 48 * 48, "a button has all its sizes");
    use({"A", "B", "Y"});
    check(version() != before && picture(kA) != x, "another letter is another picture");
    const std::vector<uint32_t> title = picture(0x169F2321518EAFA5);  // 48 x 48
    check(title.size() == x.size() && title[94 * 192 + 16] == 0xFF000000 && !(title[2 * 192 + 2] >> 24), "the title's button lies on its black disc");
    use({"A", "B", "Select"});
    check(picture(kA).empty(), "a word does not fit on a button");
    for (const char* mark : {"\u2715", "\u25CB", "\u25A1", "\u25B3", "L1", "R2", "LB", "RT", "ZL"}) use({"A", "B", mark}), check(!picture(kA).empty(), mark);
}

int main(int n, char** v) {
    if (n < 2) return fprintf(stderr, "redraw_test NEW_FOLDER [without-chip]\n"), 2;
    setvbuf(stdout, nullptr, _IONBF, 0);  // a test that ends the program shows how far it came
    if (!std::filesystem::create_directory(v[1])) return fprintf(stderr, "%s is there already\n", v[1]), 2;
    check(Enlarger::chip().empty() == (n > 2), n > 2 ? "there is no graphics chip" : "there is a graphics chip to try");
    const std::string path = std::string(v[1]) + "/pictures";
    shapes();
    drawn_rules();
    lost_lines();
    lost_rim();
    button_pictures();
    half_files(path);
    outdated(path);
    notes(path);
    list(path);
    rules(path);
    work(path);
    faults(path);
    for (const auto& [size, count] : {std::pair{64, 30}, {160, 38}, {160, 700}, {600, 700}, {600, 20000}}) specks(size, count);
    printf(g_wrong ? "%d WRONG\n" : "all right\n", g_wrong);
    log_flush();
    return g_wrong != 0;
}
