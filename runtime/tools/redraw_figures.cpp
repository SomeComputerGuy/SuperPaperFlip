// redraw_figures FILE OUT: the drawings of one of the game's figure files (a/*-) into OUT, with the time it takes
#include <chrono>
#include <cstdio>

#include "../src/redraw/make_figures.h"
#include "../src/runtime.h"
#include "recomp_table.h"

// there is no code of the game, which crash reports would look up
const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;

namespace {

class OneFile : public disc::Partition {
public:
    explicit OneFile(FILE* f) : f_(f) {
        fseek(f, 0, SEEK_END);
        parts_[0] = {"a/file-", uint32_t(ftell(f))};
    }
    ~OneFile() override { fclose(f_); }

protected:
    bool read_part(uint64_t, const Part&, uint32_t from, uint32_t size, uint8_t* to) override { return !fseek(f_, long(from), SEEK_SET) && fread(to, size, 1, f_) == 1; }

private:
    FILE* f_;
};

}  // namespace

int main(int n, char** v) {
    FILE* f = n > 2 ? fopen(v[1], "rb") : nullptr;
    if (!f) return fprintf(stderr, "redraw_figures FILE OUT\n"), 2;
    OneFile file(f);
    std::atomic<unsigned> progress;
    const std::string error = redraw::make_figures(file, v[2], "test", progress, [] { return false; });
    if (!error.empty()) return fprintf(stderr, "%s\n", error.c_str()), 1;
    log_flush();
    return 0;
}
