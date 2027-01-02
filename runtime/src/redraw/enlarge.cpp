#include "enlarge.h"

#include <cpu.h>
#include <gpu.h>
#include <net.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

extern const char redraw_param[], redraw_param_end[];  // cmake/redraw.cmake
extern const unsigned char redraw_model[];
void log_msg(const char* fmt, ...);

extern "C" void superpaperflip_ncnn_log(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    log_msg("[ncnn] %s", line);
}

namespace redraw {
namespace {
constexpr int kTile = 192;   // the chip does no more in one go: it would hold up the picture on the screen
constexpr int kSeam = 10;     // texels around a part that it needs to know, as Real-ESRGAN has it
constexpr int kOutside = 4;   // and where nothing is drawn around it

struct Part {
    int x0, y0, x1, y1;
};

// The drawn texels of a part, and one more on each side: the edge is drawn between them.
Part drawn(const Drawing& d, Part p) {
    Part in{p.x1, p.y1, p.x0, p.y0};
    for (int y = p.y0; y < p.y1; y++)
        for (int x = p.x0; x < p.x1; x++)
            if (d.texels[size_t(y) * d.w + x] >> 31) in = {std::min(in.x0, x), std::min(in.y0, y), std::max(in.x1, x + 1), std::max(in.y1, y + 1)};
    return {std::max(in.x0 - 1, p.x0), std::max(in.y0 - 1, p.y0), std::min(in.x1 + 1, p.x1), std::min(in.y1 + 1, p.y1)};
}
}  // namespace

Enlarger::Enlarger() = default;
Enlarger::~Enlarger() {
    chip_.reset();
    ncnn::destroy_gpu_instance();
}
bool Enlarger::reads_bc7() const { return ncnn::get_gpu_info().physicalDevicefeatures().textureCompressionBC; }
bool Enlarger::reads_astc() const { return ncnn::get_gpu_info().physicalDevicefeatures().textureCompressionASTC_LDR; }

// The driver that the app brings can't drive every chip.
static int chips() {
    int n = ncnn::get_gpu_count();
#ifdef __ANDROID__
    if (n < 1 && superpaperflip_vulkan) {
        superpaperflip_vulkan = nullptr;
        ncnn::destroy_gpu_instance();
        n = ncnn::get_gpu_count();
    }
#endif
    return n;
}

bool Enlarger::powervr() { return ncnn::get_gpu_info().vendor_id() == 0x1010; }

enum class Way { Matrices, Halves, Plain };

static std::unique_ptr<ncnn::Net> load(bool by_chip, Way way = Way::Plain) {
    auto net = std::make_unique<ncnn::Net>();
    net->opt.use_vulkan_compute = by_chip;
    net->opt.use_fp16_packed = net->opt.use_fp16_storage = net->opt.use_fp16_arithmetic = by_chip ? way != Way::Plain : ncnn::cpu_support_arm_asimdhp() != 0;
    if (!by_chip && net->opt.use_fp16_arithmetic) net->opt.use_winograd63_convolution = false;
    if (way != Way::Matrices) net->opt.use_cooperative_matrix = false;
    if (way == Way::Plain) net->opt.use_fp16_uniform = net->opt.use_subgroup_ops = net->opt.use_shader_local_memory = false;
    net->opt.num_threads = 1;
    if (by_chip) net->set_vulkan_device(ncnn::get_default_gpu_index());
    // where ncnn uses memory again, PowerVR's results are wrong now and then: https://github.com/Tencent/ncnn/issues/6935
    if (by_chip && Enlarger::powervr()) net->opt.lightmode = false;
    const std::string param(redraw_param, redraw_param_end);
    if (net->load_param_mem(param.c_str()) || !net->load_model(redraw_model)) return nullptr;
    return net;
}

// Some drivers calculate nonsense without an error (Qualcomm's for the Adreno 740): does this one agree with the processor about two drawings?
struct Trial {
    ncnn::Mat in, out;
};
static std::vector<Trial> trials(const std::function<bool()>& cancel) {
    const std::unique_ptr<ncnn::Net> processor = load(false);
    if (!processor) return {};
    std::vector<Trial> all(2);
    for (size_t n = 0; n < all.size(); n++) {
        if (cancel()) return {};
        const int side = n ? kTile + 2 * kSeam : 40;
        ncnn::Mat& in = all[n].in;
        in.create(side, side, 3);
        for (int c = 0; c < 3; c++)
            for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++) {
                    const int dx = x - side / 2, dy = y - side / 2, r = dx * dx + dy * dy;
                    in.channel(c).row(y)[x] = n ? 0.5f + 0.3f * std::sin(float(r) / float(150 + 40 * c)) + ((x * 7 + y * 3) % 31 < 4 ? 0.2f : (x / 5 + y / 9) % 3 * 0.05f)
                                              : r < 100 + 60 * c ? 0.9f - 0.2f * c : (x / 8 + y / 8) % 2 ? 0.3f : 0.1f * c;
                }
        ncnn::Extractor e = processor->create_extractor();
        if (e.input("data", in) || e.extract("output", all[n].out)) return {};
    }
    return all;
}
static bool right(const ncnn::Net& chip, const std::vector<Trial>& trials, const char* name) {
    constexpr int kMost = 32;  // of 255; right ones are off by less than 8
    for (size_t n = 0; n < trials.size(); n++) {
        const Trial& t = trials[n];
        ncnn::Extractor e = chip.create_extractor();
        ncnn::Mat result;
        if (e.input("data", t.in) || e.extract("output", result) || result.w != t.out.w || result.h != t.out.h || result.c != t.out.c) {
            log_msg("[redraw] %s: test picture %zu of %zu has no result", name, n + 1, trials.size());
            return false;
        }
        float furthest = 0;
        size_t wrong = 0, no_number = 0;
        for (int c = 0; c < result.c; c++)
            for (int y = 0; y < result.h; y++)
                for (int x = 0; x < result.w; x++) {
                    const float off = std::abs(result.channel(c).row(y)[x] - t.out.channel(c).row(y)[x]) * 255;
                    no_number += std::isnan(off);
                    wrong += !(off < kMost);
                    furthest = std::max(furthest, off);
                }
        log_msg("[redraw] %s: test picture %zu of %zu is %s, furthest off by %.1f of 255, %zu of %zu values wrong, %zu no number", name, n + 1, trials.size(),
                wrong ? "wrong" : "right", furthest, wrong, size_t(result.w) * result.h * result.c, no_number);
        if (wrong) return false;
    }
    return true;
}

std::unique_ptr<Enlarger> Enlarger::open() {
    std::unique_ptr<Enlarger> e(new Enlarger);
    return chips() < 1 ? nullptr : std::move(e);
}

bool Enlarger::use_chip(std::string& error, bool matrices, const std::function<void()>& begins, const std::function<bool()>& cancel) {
    const std::vector<Trial> known = trials(cancel);
    if (known.empty()) return error = "the network can't be loaded", false;
    begins();
    for (const auto& [way, name] : {std::pair{Way::Matrices, "with cooperative matrices"}, {Way::Halves, "without cooperative matrices"}, {Way::Plain, "the plain way"}}) {
        if (cancel()) break;
        if (way == Way::Matrices && (!matrices || !ncnn::get_gpu_info().support_cooperative_matrix())) continue;
        error.clear();
        if (!(chip_ = load(true, way))) error = "the network can't be loaded";
        else if (right(*chip_, known, name)) {
            log_msg("[redraw] the graphics chip does it %s", name);
            break;
        }
        chip_.reset();
        log_msg("[redraw] the graphics chip can't do it %s", name);
    }
    return by_chip();
}
void Enlarger::leave_chip() { chip_.reset(); }

// Asked once: several threads want to know it, and ncnn has one instance for all of them.
std::string Enlarger::chip() {
    static const std::string known = [] {
        std::string name;
        if (chips() > 0) {
            const VkPhysicalDeviceProperties& p = ncnn::get_gpu_info().physicalDeviceProperties();
            name = std::string(p.deviceName) + " " + std::to_string(p.driverVersion) + " " + std::to_string(p.apiVersion);
        }
        ncnn::destroy_gpu_instance();  // the game does not need it
        return name;
    }();
    return known;
}

static std::vector<Color> enlarged(const ncnn::Net& net, const std::vector<Color>& colors, const Drawing& d, const std::function<bool()>& stop) {
    const int w = d.w, h = d.h, wide = w * kTimes, across = (w + kTile - 1) / kTile, down = (h + kTile - 1) / kTile;
    std::vector<Color> out(size_t(wide) * h * kTimes);
    for (int y = 0; y < h * kTimes; y++)
        for (int x = 0; x < wide; x++) out[size_t(y) * wide + x] = colors[size_t(y / kTimes) * w + x / kTimes];
    for (int n = 0; n < across * down; n++) {
        if (stop && stop()) return {};
        const int column = n % across, row = n / across;
        const Part all{w * column / across, h * row / down, w * (column + 1) / across, h * (row + 1) / down}, p = drawn(d, all);
        if (p.x0 >= p.x1 || p.y0 >= p.y1) continue;
        auto margin = [](bool seam) { return seam ? kSeam : kOutside; };
        const int left = margin(p.x0 == all.x0 && column), right = margin(p.x1 == all.x1 && column + 1 < across);
        const int above = margin(p.y0 == all.y0 && row), below = margin(p.y1 == all.y1 && row + 1 < down);
        const int tw = p.x1 - p.x0, th = p.y1 - p.y0;
        ncnn::Mat in(left + tw + right, above + th + below, 3);
        for (int c = 0; c < 3; c++)
            for (int y = 0; y < in.h; y++) {
                float* to = in.channel(c).row(y);
                const Color* from = &colors[size_t(std::clamp(p.y0 + y - above, 0, h - 1)) * w];
                for (int x = 0; x < in.w; x++) to[x] = from[std::clamp(p.x0 + x - left, 0, w - 1)][c] / 255;
            }
        ncnn::Extractor e = net.create_extractor();
        ncnn::Mat result;
        if (e.input("data", in) || e.extract("output", result) || result.w != in.w * kTimes || result.h != in.h * kTimes || result.c != 3) return {};
        for (int c = 0; c < 3; c++)
            for (int y = 0; y < th * kTimes; y++) {
                const float* from = result.channel(c).row(y + above * kTimes) + left * kTimes;
                Color* to = &out[size_t(p.y0 * kTimes + y) * wide + p.x0 * kTimes];
                for (int x = 0; x < tw * kTimes; x++) to[x][c] = std::clamp(from[x] * 255, 0.0f, 255.0f);
            }
    }
    return out;
}

std::vector<Color> Enlarger::run(const std::vector<Color>& colors, const Drawing& d) const { return enlarged(*chip_, colors, d, {}); }
std::vector<Color> Enlarger::run_by_processor(const std::vector<Color>& colors, const Drawing& d, const std::function<bool()>& stop) {
    std::call_once(loaded_, [&] { processor_ = load(false); });
    return processor_ ? enlarged(*processor_, colors, d, stop) : std::vector<Color>();
}

}  // namespace redraw
