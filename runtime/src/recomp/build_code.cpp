#include "build_code.h"

#include <chrono>
#include <climits>
#include <cstdlib>
#include <thread>

#include "../runtime.h"
#include "compile.h"
#include "loader.h"
#include "locals.h"

extern "C" const char superpaperflip_ops_bc[], superpaperflip_ops_bc_end[];

namespace recomp {

std::atomic<size_t> g_compile_done{0}, g_compile_total{0};
std::atomic<unsigned> g_compile_progress{0};
std::atomic<bool> g_compile_cancel{false};

static CompileOptions options_for(const Source& source, const std::string& outDir) {
    CompileOptions opt;
    opt.source = source;
    opt.hooksText = hooks_text(source);
    opt.opsBitcode.assign(superpaperflip_ops_bc, superpaperflip_ops_bc_end);
    opt.outDir = outDir;
    opt.baseKey = code_base_key(source);
    opt.cacheKey = code_cache_key(source, outDir);
    opt.partKey = code_part_key();
    if (const char* o = getenv("SUPERPAPERFLIP_RECOMPILE_OPT")) opt.optLevel = atoi(o);
    return opt;
}

#ifdef _WIN32
bool compile_part(const Source& source, const std::string& outDir, const std::string& memory, size_t index) {
    return compile_part(options_for(source, outDir), index, memory);
}
#endif

std::string compile_code(const Source& source, const std::string& outDir, std::vector<std::string>& objects) {
    CompileOptions opt = options_for(source, outDir);
#ifdef _WIN32
    opt.worker = {"--prepare-part", source.path, source.id, outDir};
#endif
    const char* tv = getenv("SUPERPAPERFLIP_TV");
    opt.tv = tv && atoi(tv) == 1;
    opt.jobs = choose_jobs(std::thread::hardware_concurrency(), opt.tv);
    if (const char* j = getenv("SUPERPAPERFLIP_RECOMPILE_JOBS")) {
        long jn = strtol(j, nullptr, 10);
        if (jn > 0) opt.jobs = (unsigned)(jn > INT_MAX ? INT_MAX : jn);
    }
    g_compile_done = 0;
    g_compile_total = 0;
    g_compile_progress = 0;
    opt.progress = &g_compile_progress;
    opt.modulesDone = &g_compile_done;
    opt.modulesTotal = &g_compile_total;
    opt.cancel = &g_compile_cancel;
    std::atomic<long> peak{0};
    opt.peakKB = &peak;
    std::atomic<bool> finished{false};
    std::thread progress([&] {
        for (int t = 0; !finished; t++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (t % 100 != 99) continue;
            LOG("[recomp] %zu of %zu modules done, peak memory %ld MB", g_compile_done.load(), g_compile_total.load(), peak.load() / 1024);
        }
    });
    LOG("[recomp] compiling at -O%d with up to %u jobs for %s", opt.optLevel, opt.jobs, host_processor().c_str());
    CompileResult res;
    std::string err;
    bool ok = compile_game_killable(opt, res, err);
    finished = true;
    progress.join();
    objects = res.objects;
    if (err == "cancelled") {
        LOG("[recomp] cancelled: %zu of %zu modules done now in %.1f s with %u jobs, peak memory %ld MB", res.compiled, (size_t)g_compile_total.load(),
            res.seconds, res.jobs, peak.load() / 1024);
        return err;
    }
    LOG("[recomp] %s: %zu functions, %zu modules (%zu compiled now, %zu kept), %zu instructions (%zu unknown) in %.1f s with %u jobs, peak memory %ld MB; registers in locals: %zu "
        "functions, %zu kept in the struct (%s)%s%s", ok ? "done" : "FAILED", res.functions, res.modules, res.compiled, res.kept, res.instructions, res.unhandled, res.seconds,
        res.jobs, peak.load() / 1024, res.localized, res.localFallback, code_switches().c_str(), ok ? "" : ": ", ok ? "" : err.c_str());
    return ok ? "" : err.empty() ? "failed" : err;
}

}  // namespace recomp
