// redraw_pictures FILE OUT: the redrawn pictures of one of the game's files (a/*-, map/*.bin or a TPL file) into OUT, with the time it
// takes; if FILE is a folder with an unpacked disc, those of the whole game
// redraw_pictures --changed RULES BEFORE AFTER [BEFORE AFTER ...]: writes changed.inc to the standard output, with the pictures that
// differ between two such files under the number RULES
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>

#include "../src/redraw/changed.h"
#include "../src/redraw/make_pictures.h"
#include "../src/redraw/pictures.h"
#include "../src/runtime.h"
#include "recomp_table.h"

// there is no code of the game, which crash reports would look up
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

namespace {

class OneFile : public disc::Partition {
public:
    OneFile(FILE* f, const std::string& name) : f_(f) {
        fseek(f, 0, SEEK_END);
        parts_[0] = {name.find(".bin") != std::string::npos ? "map/file.bin" : name.ends_with(".tpl") ? "file.tpl" : "a/file-", uint32_t(ftell(f))};
    }
    ~OneFile() override { fclose(f_); }

protected:
    bool read_part(uint64_t, const Part&, uint32_t from, uint32_t size, uint8_t* to) override { return !fseek(f_, long(from), SEEK_SET) && fread(to, size, 1, f_) == 1; }

private:
    FILE* f_;
};

int write_changed(uint32_t rules, int n, char** files) {
    std::map<uint64_t, uint32_t> all;
    for (const redraw::Changed& c : redraw::kChanged)
        if (c.texture && c.rules != rules) all[c.texture] = c.rules;  // those of this change are looked for again
    for (; n > 1; n -= 2, files += 2) {
        const auto before = redraw::Pictures::open(files[0]), after = redraw::Pictures::open(files[1]);
        if (!before || !after || before->packing() != after->packing()) return fprintf(stderr, "can't compare %s with %s\n", files[0], files[1]), 1;
        size_t changed = 0, more = 0, gone = 0;
        for (const uint64_t texture : before->textures()) gone += !after->find(texture);
        for (const uint64_t texture : after->textures()) {
            const auto was = before->find(texture), is = after->find(texture);
            const auto now = after->read(*is), old = was ? before->read(*was) : now;
            if (now.empty() || old.empty()) return fprintf(stderr, "%016llX cannot be read\n", (unsigned long long)texture), 1;
            if (!was) all[texture] = rules, more++;
            else if (old != now) all[texture] = rules, changed++;
        }
        if (gone) return fprintf(stderr, "%zu pictures are not drawn any more: devices would keep them\n", gone), 1;
        fprintf(stderr, "%s: %zu of %zu changed, %zu more\n", files[1], changed, after->count(), more);
    }
    for (const auto& [texture, number] : all) printf("    {0x%016llX, %u},\n", (unsigned long long)texture, number);
    return 0;
}

}  // namespace

int main(int n, char** v) {
    if (n > 1 && std::string(v[1]) == "--changed") {
        const int rules = n > 4 && n % 2 ? atoi(v[2]) : 0;
        if (rules < int(redraw::kRules) || rules < 1 || rules > 0xFFFF) return fprintf(stderr, "redraw_pictures --changed RULES BEFORE AFTER ..., RULES from %u on\n", redraw::kRules), 2;
        return write_changed(uint32_t(rules), n - 3, v + 3);
    }
    std::unique_ptr<disc::Partition> disc;
    std::string why = "redraw_pictures FILE OUT";
    if (n > 2 && std::filesystem::is_directory(v[1])) disc = disc::open_folder(v[1], why);
    else if (FILE* f = n > 2 ? fopen(v[1], "rb") : nullptr) disc = std::make_unique<OneFile>(f, v[1]);
    if (!disc) return fprintf(stderr, "%s\n", why.c_str()), 2;
    std::atomic<unsigned> progress;
    const std::string error = redraw::make_pictures(*disc, v[2], "test", {400u << 20, 2}, progress, [] { return false; });
    if (!error.empty()) return fprintf(stderr, "%s\n", error.c_str()), 1;
    log_flush();
    return 0;
}
