#include "font.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <utility>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma clang diagnostic pop

namespace ui {
namespace {

constexpr size_t kKeptLines = 256, kKeptPixels = 16 << 20;
constexpr int kShadowPad = 5;
constexpr const char* kGameFonts[] = {"mario", "pop", "popL", "popO"};
constexpr const char* kJapanese = "jp";

constexpr std::pair<char32_t, char32_t> kStandIns[] = {{U'\u2192', U'\u00BB'}, {U'\u2190', U'\u00AB'}, {U'\u2212', U'\u2013'}, {U'\u2265', U'>'}};

using Pixels = std::vector<uint8_t>;

struct Mask {
    int w = 0, h = 0, left = 0, pad = 0;
    Pixels letter, edge, shade;
};

struct Drawn {
    ImagePtr image;
    int left = 0, pad = 0;
};

Pixels shadow(const Pixels& alpha, int w, int h) {
    Pixels s(alpha.size()), t(alpha.size());
    if (h > 2) std::copy(alpha.begin(), alpha.end() - 2 * w, s.begin() + 2 * w);
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int sum = 0;
                for (int d = -2; d <= 2; d++) sum += s[y * w + std::clamp(x + d, 0, w - 1)];
                t[y * w + x] = (uint8_t)(sum / 5);
            }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int sum = 0;
                for (int d = -2; d <= 2; d++) sum += t[std::clamp(y + d, 0, h - 1) * w + x];
                s[y * w + x] = (uint8_t)(sum / 5);
            }
    }
    for (uint8_t& v : s) v = (uint8_t)(v * 45 / 100);
    return s;
}

Drawn coloured(const Mask& m, Color fill, Color edge) {
    Pixels out(m.edge.size() * 4);
    for (size_t i = 0; i < m.edge.size(); i++) {
        const int t = m.letter[i], a = m.edge[i];
        if (!a && (m.shade.empty() || !m.shade[i])) continue;
        for (int c = 0; c < 3; c++) {
            const int o = edge >> (16 - 8 * c) & 0xFF, f = fill >> (16 - 8 * c) & 0xFF;
            out[i * 4 + c] = (uint8_t)((o + (f - o) * t / 255) * a / 255);
        }
        out[i * 4 + 3] = (uint8_t)(m.shade.empty() ? a : a + m.shade[i] * (255 - a) / 255);
    }
    return {std::make_shared<Image>(m.w, m.h, std::move(out)), m.left, m.pad};
}

Pixels grown(const Pixels& ink, int w, int h, float reach) {
    Pixels edge = ink;
    if (reach <= 0) return edge;
    const int r = (int)std::ceil(reach);
    const int side = 2 * r + 1;
    std::vector<int> near((size_t)side * side);
    for (int i = 0; i < side * side; i++) near[i] = (int)std::lround(256 * std::clamp(reach + 0.5f - std::hypot((float)(i % side - r), (float)(i / side - r)), 0.0f, 1.0f));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int v = ink[y * w + x];
            if (!v) continue;
            if (x > 0 && x < w - 1 && y > 0 && y < h - 1 && ink[y * w + x - 1] >= v && ink[y * w + x + 1] >= v && ink[(y - 1) * w + x] >= v && ink[(y + 1) * w + x] >= v)
                continue;
            for (int dy = std::max(-r, -y); dy <= std::min(r, h - 1 - y); dy++)
                for (int dx = std::max(-r, -x); dx <= std::min(r, w - 1 - x); dx++) {
                    uint8_t& e = edge[(y + dy) * w + x + dx];
                    e = std::max(e, (uint8_t)std::min(255, v * near[(dy + r) * side + dx + r] >> 8));
                }
        }
    return edge;
}

class Lines {
public:
    template <class Make>
    const Drawn& get(const std::u32string& s, float size, Color fill, Color edge, int style, Make make) const {
        std::string key((const char*)s.data(), s.size() * sizeof(char32_t));
        for (uint32_t v : {std::bit_cast<uint32_t>(size), fill, edge, (uint32_t)style}) key.append((const char*)&v, sizeof v);
        const auto it = kept_.find(key);
        if (it != kept_.end()) return it->second;
        if (kept_.size() >= kKeptLines || pixels_ >= kKeptPixels) {
            kept_.clear();
            pixels_ = 0;
        }
        const Drawn& d = kept_[key] = coloured(make(), fill, edge);
        pixels_ += (size_t)d.image->w * d.image->h;
        return d;
    }

private:
    mutable std::unordered_map<std::string, Drawn> kept_;
    mutable size_t pixels_ = 0;
};

class SystemFont final : public Font {
public:
    bool load(const std::string& file, int index) {
        std::ifstream in(file, std::ios::binary);
        return use({std::istreambuf_iterator<char>(in), {}}, index);
    }

    bool use(std::string data, int index) {
        data_ = std::move(data);
        const int offset = data_.size() > 64 ? stbtt_GetFontOffsetForIndex((const uint8_t*)data_.data(), index & 0xFFFF) : -1;
        if (offset < 0 || !stbtt_InitFont(&info_, (const uint8_t*)data_.data(), offset)) return false;
        stbtt_GetFontVMetrics(&info_, &up_, &down_, &gap_);
        return up_ > down_;
    }

    bool has(const std::u32string& s) const {
        return ready() && std::all_of(s.begin(), s.end(), [&](char32_t c) { return c == U'\n' || stbtt_FindGlyphIndex(&info_, (int)c) != 0; });
    }

    bool covers(const std::u32string&) const override { return true; }

    float width(const std::u32string& s, float size) const override {
        const float k = scale(size);
        float w = 0;
        for (char32_t c : s) w += advance(c) * k;
        return w;
    }

    float height(float size) const override { return ready() ? (up_ - down_ + gap_) * scale(size) : size * 1.2f; }

    void draw(Canvas& canvas, const std::u32string& s, float x, float y, float size, Color fill, Color edge, int style) const override {
        if (!ready() || s.empty()) return;
        const float px = std::max(1.0f, std::round(size * 4)) / 4;
        const Drawn& d = lines_.get(s, px, fill, edge, style, [&] {
            Mask m = mask(s, px, fill != edge);
            if (style & kShadow) m.shade = shadow(m.edge, m.w, m.h);
            return m;
        });
        canvas.image(d.image, {std::round(x) - d.left, std::round(y) - d.pad, (float)d.image->w, (float)d.image->h}, 0xFFFFFF | (fill & 0xFF000000));
    }

private:
    bool ready() const { return !data_.empty() && up_ > down_; }
    float scale(float size) const { return ready() ? stbtt_ScaleForMappingEmToPixels(&info_, size) : 0; }

    int drawn(char32_t c) const {
        if (!stbtt_FindGlyphIndex(&info_, (int)c))
            for (const auto& [missing, instead] : kStandIns)
                if (c == missing) return (int)instead;
        return (int)c;
    }

    int advance(char32_t c) const {
        if (!ready()) return 0;
        const auto it = advances_.find(c);
        if (it != advances_.end()) return it->second;
        int a = 0, l = 0;
        stbtt_GetCodepointHMetrics(&info_, drawn(c), &a, &l);
        return advances_[c] = a;
    }

    Mask mask(const std::u32string& s, float size, bool outlined) const {
        const float k = scale(size);
        const int r = outlined ? std::max(1, (int)std::lround(size * 0.08f)) : 0;
        Mask m;
        m.left = (int)std::ceil(size / 4) + r;
        m.pad = r + 1;
        m.w = (int)std::ceil(width(s, size)) + 2 * m.left;
        m.h = (int)std::ceil((up_ - down_) * k) + 2 * m.pad;
        Pixels ink((size_t)m.w * m.h);
        float at = (float)m.left;
        const int base = m.pad + (int)std::lround(up_ * k);
        for (char32_t c : s) {
            int x0, y0, x1, y1;
            const float shift = at - std::floor(at);
            const int code = drawn(c);
            stbtt_GetCodepointBitmapBoxSubpixel(&info_, code, k, k, shift, 0, &x0, &y0, &x1, &y1);
            const int w = x1 - x0, h = y1 - y0;
            if (w > 0 && h > 0) {
                Pixels g((size_t)w * h);
                stbtt_MakeCodepointBitmapSubpixel(&info_, g.data(), w, h, w, k, k, shift, 0, code);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        const int dx = (int)std::floor(at) + x0 + x, dy = base + y0 + y;
                        if (dx >= 0 && dx < m.w && dy >= 0 && dy < m.h) ink[(size_t)dy * m.w + dx] = std::max(ink[(size_t)dy * m.w + dx], g[(size_t)y * w + x]);
                    }
            }
            at += advance(c) * k;
        }
        m.edge = grown(ink, m.w, m.h, (float)r);
        m.letter = outlined ? std::move(ink) : Pixels(m.edge.size(), 255);
        return m;
    }

    std::string data_;
    stbtt_fontinfo info_{};
    int up_ = 0, down_ = 0, gap_ = 0;
    mutable std::unordered_map<char32_t, int> advances_;
    Lines lines_;
};

SystemFont g_system, g_game;

bool one_of(char32_t c, const char32_t* all) { return std::u32string_view(all).find(c) != std::u32string_view::npos; }

std::vector<std::u32string> pieces(const std::u32string& para) {
    constexpr const char32_t* kNotFirst = U"、。，．,・：；:;？！?!）)」』】〕〉》］｝”’ー～…％%々ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ";
    constexpr const char32_t* kNotLast = U"（(「『【〔〈《［｛“‘";
    const auto letter = [](char32_t c) { return (c | 32) - U'a' < 26 || (c >= 0xC0 && c < 0x530); };
    std::vector<std::u32string> out;
    size_t from = 0;
    for (size_t i = 1; i < para.size(); i++) {
        const char32_t a = para[i - 1], b = para[i];
        const bool hyphen = a == U'-' && i > 1 && letter(para[i - 2]) && letter(b);
        if (!hyphen && b != U' ' && (a == U' ' || (a < 0x3000 && b < 0x3000) || one_of(b, kNotFirst) || one_of(a, kNotLast))) continue;
        out.push_back(para.substr(from, i - from));
        from = i;
    }
    out.push_back(para.substr(from));
    return out;
}

}  // namespace

std::u32string wide(const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = (uint8_t)s[i++];
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        char32_t v = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
        for (; more > 0 && i < s.size() && ((uint8_t)s[i] & 0xC0) == 0x80; more--) v = v << 6 | ((uint8_t)s[i++] & 63);
        out.push_back(v);
    }
    return out;
}

bool use_system_font(const std::string& file, int index, const std::u32string& needed) {
    g_system = {};
    if (g_system.load(file, index) && g_system.has(needed)) return true;
    g_system = {};
    return false;
}

void use_game_font(std::string file) {
    g_game = {};
    if (!g_game.use(std::move(file), 0)) g_game = {};
}

const Font& font(Face face, const std::u32string& text) { return face == kGame && g_game.has(text) ? g_game : g_system; }

std::vector<std::u32string> wrap(const Font& f, const std::u32string& text, float size, float room) {
    std::vector<std::u32string> out;
    for (size_t from = 0; from <= text.size();) {
        const size_t end = std::min(text.find(U'\n', from), text.size());
        std::u32string line;
        for (const std::u32string& piece : pieces(text.substr(from, end - from))) {
            const std::u32string word = !piece.empty() && piece[0] == U' ' ? piece.substr(1) : piece;
            if (!line.empty() && f.width(line + piece, size) <= room) {
                line += piece;
                continue;
            }
            if (!line.empty()) out.push_back(std::exchange(line, {}));
            for (char32_t c : word) {
                if (!line.empty() && f.width(line + c, size) > room) out.push_back(std::exchange(line, {}));
                line += c;
            }
        }
        out.push_back(line);
        from = end + 1;
    }
    return out;
}

}  // namespace ui
