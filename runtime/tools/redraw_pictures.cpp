// redraw_pictures FILE OUT: the redrawn pictures of one of the game's files (a/*-, map/*.bin or a TPL file) into OUT, with the time it
// takes; if FILE is a folder with an unpacked disc, those of the whole game
#include <chrono>
#include <cstdio>
#include <filesystem>

#include "../src/redraw/make_pictures.h"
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

}  // namespace

int main(int n, char** v) {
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
