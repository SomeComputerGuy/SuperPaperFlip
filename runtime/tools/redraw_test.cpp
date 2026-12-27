// The redrawing of the game's pictures (runtime/src/redraw), tried out with pictures of its own.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>

#include "../src/redraw/pictures.h"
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
        if (const auto p = Pictures::open(path)) right &= (p->find(1) != nullptr) == (size >= one) && p->finished("A") == (size == all.size());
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
        p->add(5, 4, 4, levels_of(4, 4, 3)), p->finish("A"), p->give_up("chip 1");
    }
    const auto p = Pictures::open(path);
    check(p && !p->deaths(5) && p->finished("A") && !p->finished("B") && p->gave_up("chip 1") && !p->gave_up("chip 2"), "what is done is known");
    const auto other = Pictures::make(path, Packing::BC7);
    check(other && !other->count() && !other->finished("A"), "another packing begins anew, for all versions of the game");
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

int main(int n, char** v) {
    if (n < 2) return fprintf(stderr, "redraw_test NEW_FOLDER\n"), 2;
    if (!std::filesystem::create_directory(v[1])) return fprintf(stderr, "%s is there already\n", v[1]), 2;
    const std::string path = std::string(v[1]) + "/pictures";
    half_files(path);
    notes(path);
    for (const auto& [size, count] : {std::pair{64, 30}, {160, 38}, {160, 700}, {600, 700}, {600, 20000}}) specks(size, count);
    printf(g_wrong ? "%d WRONG\n" : "all right\n", g_wrong);
    log_flush();
    return g_wrong != 0;
}
