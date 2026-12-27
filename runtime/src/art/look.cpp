#include "look.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <utility>

#include "../platform.h"
#include "../recomp/wii_program.h"
#include "../runtime.h"
#include "figure.h"
#include "heart.h"
#include "lettering.h"

namespace art {
namespace {

constexpr uint32_t kMagic = 0x53504C4B, kVersion = 1, kMostPictures = 256, kRun = 0x80000000;
constexpr float kScale = 6;                                                  // pixels for one of the game's units
constexpr float kLeastTall = 125;                                            // small ones are drawn larger
constexpr float kWalkStep = 4, kPoseStep = 10, kWalkLong = 120, kPoseLong = 96;  // frames
constexpr float kDashWide = 200, kPixlWide = 120, kDashStep = 2, kDashLong = 60;                // pixels; frames: 30 pictures a second, as the pages have
constexpr int kHeartWide = 120, kHeartTall = 105, kHeartPictures = 45;             // pixels; also 30 a second
constexpr size_t kRowAhead = 3, kGuestsAhead = 1;
constexpr int kKept = 32;     // so many of the row are kept in files: a page may only be there for a few seconds
constexpr int kAtOnce = 24;   // so many are drawn without a rest: enough that nobody is on the page twice
constexpr int kRest = 9;      // then it rests so many times as long as it worked, and those from the files come again: about a tenth of a core

constexpr uint64_t kQuickUs = 10000;  // longer than it takes to read one from its file

struct Role {
    const char *file, *prefix = "", *pose = "S_1", *walk = "W_1";  // the names of its motions begin with `prefix`
};
// Everybody in the game who can walk: first those that everybody knows, then all the others mixed.
constexpr Role kCast[] = {
    {"p_mario", "mario_", "T_2"}, {"p_peach", "", "T_2"}, {"p_kuppa", "", "N_1d"}, {"p_luigi", "luigi_", "T_2"}, {"e_heiho", "heiho_"}, {"e_kuribo", "kuribo_"}, {"n_nokonoko", "NOK_", "S_3"},
    {"e_2D_manera", "2D_manera_"}, {"e_dmen"}, {"e_dark_luigi", "d_luigi_", "L_2"}, {"n_kinoipio", "", "S_2"}, {"e_ddtas"}, {"n_nasta", "", "S_2"}, {"n_machi_dearle", "", "S_2"}, {"FRY_infom"},
    {"FRY_bakudan"}, {"e_mage_b"}, {"n_machi_tizuya"}, {"e_chorobon", "CBN_"}, {"e_smra3"}, {"n_stg5_taiin_a"}, {"e_kamek_r", "KMR_"}, {"n_machi_c_dearle"},
    {"e_2D_manera6", "2D_manera_"}, {"e_ntl_b"}, {"n_stg1_child_boy"}, {"e_gabon", "gabon_"}, {"e_u_kurage"}, {"p_dot_luigi"}, {"e_kozun_w"}, {"n_machi_oryouri"},
    {"e_burosu_f", "BRO_"}, {"e_sinemon_w", "SIN_"}, {"n_stg5_genjin_b"}, {"e_heiho_p", "heiho_p_"}, {"n_machi_bar"}, {"e_2D_manera10", "2D_manera_"}, {"e_nin_r"},
    {"n_stg1_boy", "stg1_boy_"}, {"e_elmos"}, {"e_teresa", "", "X_1"}, {"n_utyu1"}, {"e_kmoon"}, {"n_machi_man01a"}, {"e_bomhey_m", "bomhey_m_"}, {"e_pukupuku", "pukupuku_"},
    {"n_stg3_dknyan"}, {"e_hanazoku_y"}, {"n_gaka"}, {"FRY_mini"}, {"e_mat2", "e_mat_"}, {"n_sakka"}, {"e_deat3"}, {"e_smrb3"}, {"n_stg7_fate2"}, {"e_killer_k"},
    {"n_machi_grandma01b"}, {"e_bari2"}, {"e_paid", "PAI_"}, {"n_stg1_young_man", "young_man_"}, {"e_gii3"}, {"n_angeko"}, {"FRY_dash"}, {"e_mage_y"},
    {"n_machi_woman01b"}, {"e_chorobon_g", "CBN_"}, {"e_smra5"}, {"n_stg6_tono"}, {"e_kamere"}, {"n_machi_c_shop"}, {"e_2D_manera8", "2D_manera_"}, {"e_ntl_y"},
    {"n_stg1_girl", "stg1_girl_"}, {"e_genjin_b"}, {"e_z_kuribo", "z_kuribo_"}, {"p_dot_peach"}, {"e_kuribo_y", "kuribo_"}, {"n_machi_shop"}, {"e_cheririn"},
    {"e_sinnosuke_h", "SIS_"}, {"n_stg5_genjin_d"}, {"e_jugemu", "JGM_"}, {"n_machi_boy01b"}, {"e_2D_manera3", "2D_manera_"}, {"e_nokoteki", "NKT_"},
    {"n_stg1_c_woman"}, {"e_foton"}, {"e_togenoko"}, {"n_utyu_old"}, {"e_kmoon_g"}, {"n_machi_man02a"}, {"e_borodo_g", "borodo_g_"}, {"e_sanbo", "SNB_"},
    {"n_stg3_md_nyan"}, {"e_hannya_g"}, {"n_kami"}, {"FRY_pkyrn"}, {"e_moa_a"}, {"n_salary"}, {"e_dmnyan"}, {"e_smrc2"}, {"n_stg7_mouja"}, {"e_killer_k3"},
    {"n_machi_grandpa01b"}, {"e_basabasa_g"}, {"e_pansy_k", "pansy_k_"}, {"n_stg2_mist", "n_stg2_mist"}, {"e_hana_hed", "hana_hed_"}, {"n_angel_g"}, {"FRY_hummr"},
    {"e_manm3"}, {"n_machi_woman02b"}, {"e_churant", "PAI_"}, {"e_smra7"}, {"n_stg7_devil"}, {"e_kami_kuribo", "k_kuribo_"}, {"n_machi_girl01a"}, {"e_atmic_trs"},
    {"e_octa3"}, {"n_stg1_monban_l", "stg1_monban_l_"}, {"e_giant"}, {"n_G_ang_r"}, {"p_w_peach"}, {"e_lepat"}, {"n_machi_shop_s"}, {"e_cheririn_g"}, {"e_smra2"},
    {"n_stg5_hiroshi"}, {"e_kamek_g", "KMG_"}, {"n_machi_c_card"}, {"e_2D_manera5", "2D_manera_"}, {"e_ntile"}, {"n_stg1_child"}, {"e_g_teresa_p"},
    {"e_tyusan", "CHU_"}, {"p_dot_kuppa"}, {"e_kozun"}, {"n_machi_mount"}, {"e_burosu_b", "BRO_"}, {"e_sinemon", "SIN_"}, {"n_stg5_genjin_a"}, {"e_heavy"},
    {"n_kingyo5"}, {"FRY_throw"}, {"e_nin_g"}, {"n_starl"}, {"e_dodon"}, {"e_stonemet"}, {"n_sundale", "n_stg2_mist"}, {"e_kilr_g", "KIL_"}, {"n_machi_madam01b"},
    {"e_bomhey_h", "bomhey_h_"}, {"e_ptnyan"}, {"n_stg2_syuuzin_b", "stg2_syuuzin_b_"}, {"e_hanazoku_r"}, {"n_enma"}, {"FRY_mekri"}, {"e_mat", "e_mat_"},
    {"n_rebear", "n_stg2_mist"}, {"e_deat2"}, {"e_smrb2"}, {"n_stg7_fate1"}, {"e_karon_g", "KRN_"}, {"n_machi_grandma01a"}, {"e_bari"}, {"e_octar"}, {"n_stg1_woman"},
    {"e_gii2"}, {"n_G_ang_y"}, {"FRY_count"}, {"e_mage_r"}, {"n_machi_woman01a"}, {"e_chorobon_f", "CBN_"}, {"e_smra4"}, {"n_stg5_taiin_b"}, {"e_kamek_w", "KMW_"},
    {"n_machi_c_oryouri"}, {"e_2D_manera7", "2D_manera_"}, {"e_ntl_r"}, {"n_stg1_dearle", "stg1_dearle_"}, {"e_genjin_a"}, {"e_uranoko", "NKT_"},
    {"p_dot_mario", "Dot_mario_"}, {"e_kuribo_h", "kuribo_"}, {"n_machi_roten"}, {"e_burosu_h", "BRO_"}, {"e_sinnosuke", "SIS_"}, {"n_stg5_genjin_c"}, {"e_hugumodoki"},
    {"n_machi_boy01a"}, {"e_2D_manera2", "2D_manera2_"}, {"e_ninja"}, {"n_stg1_c_man"}, {"e_flnyan"}, {"e_teresa_p"}, {"n_utyu2"}, {"e_kmoon_b"}, {"n_machi_man01b"},
    {"e_borodo", "borodo_"}, {"e_pukupuku_g", "pukupuku_"}, {"n_stg3_gdnyan"}, {"e_hannya"}, {"n_gaka2"}, {"FRY_move"}, {"e_met", "MET_"}, {"n_sakka2"}, {"e_death"},
    {"e_smrc1"}, {"n_stg7_fate3"}, {"e_killer_k2"}, {"n_machi_grandpa01a"}, {"e_basabasa"}, {"e_pansy", "pansy_"}, {"n_stg2_kansyu", "n_stg2_kansyu"},
    {"e_hana_body", "hana_body_"}, {"n_angel_b"}, {"FRY_hipat"}, {"e_manm2"}, {"n_machi_woman02a"}, {"e_chorobon_y", "CBN_"}, {"e_smra6"}, {"n_stg7_achrn"},
    {"e_kamere_bom2"}, {"n_machi_card"}, {"e_2D_manera9", "2D_manera_"}, {"e_octa2"}, {"n_stg1_man"}, {"e_gesso", "yari_dancer_"}, {"n_G_ang_b"}, {"p_kuppa_w"},
    {"e_lepa2"}, {"n_machi_shop_g"}, {"e_cheririn_b"}, {"e_smra1"}, {"n_stg5_genjirou"}, {"e_kamek", "KMK_"}, {"n_machi_c_bar"}, {"e_2D_manera4", "2D_manera_"},
    {"e_nokoteki_r", "NKT_"}, {"n_stg1_chief"}, {"e_g_teresa"}, {"e_togezo", "TGZ_"}, {"n_yuugi"}, {"e_kmoon_w"}, {"n_machi_man02b"}, {"e_bubble"},
    {"e_sanbo_m", "SNB_"}, {"n_stg4_tamara"}, {"e_hannya_p"}, {"n_kingyo"}, {"FRY_slit"}, {"e_moa_b"}, {"n_salary2"}, {"e_dodo2"}, {"e_smrc3"}, {"n_stg7_moujb"},
    {"e_kilr", "KIL_"}, {"n_machi_madam01a"}, {"e_bomhey", "bomhey_"}, {"e_phantom"}, {"n_stg2_syuuzin", "stg2_syuuzin_"}, {"e_hanazoku_p"}, {"n_dokan"}, {"FRY_info2"},
    {"e_manmo"}, {"n_noko_2", "NKT_"}, {"e_chururu"}, {"e_smrb1"}, {"n_stg7_devil2"}, {"e_karon", "KRN_"}, {"n_machi_girl01b"}, {"e_atmic_trs_p"}, {"e_octa4"},
    {"n_stg1_monban_m", "stg1_monban_m_"}, {"e_gii"}, {"n_G_ang_w"},
};
constexpr int kCount = (int)std::size(kCast);
bool flies(int who) { return std::string_view(kCast[who].file).starts_with("FRY_"); }  // a Pixl
constexpr const char* kPixls[] = {"FRY_infom", "FRY_bakudan", "FRY_slit", "FRY_hummr", "FRY_throw", "FRY_mekri", "FRY_mini", "FRY_hipat", "FRY_count", "FRY_dash", "FRY_move", "FRY_pkyrn"};
constexpr Role kFlyer = {"e_jigen", "", "S_2", "W_2"};  // with his cape spread
constexpr int kFlyerAfter = 6;                                 // so many of the row come first
// parts that the game shows only at times: an item's hat, and the sprout of its sixth chapter
constexpr const char* kTakenOff[] = {"Sp_boushi", "Kinome"};

bool draw_clip(Figure& f, int m, float step, float most, const Box& box, float scale, const std::atomic<bool>& stop, Clip& clip) {
    const Figure::Motion& motion = f.motions()[(size_t)m];
    clip.frames = std::clamp(motion.to - motion.from, 1.0f, most);
    clip.loops = motion.loops && motion.to - motion.from <= most;
    const int n = std::max(1, (int)std::lround(clip.frames / step));
    for (int i = 0; i < n; i++) {
        if (stop || !f.pose(m, motion.from + clip.frames * (float)i / (float)n)) return false;
        clip.pictures.push_back(f.draw(box, scale));
        if (clip.pictures.back().pixels.empty()) return false;
    }
    return true;
}

// how a Pixl flies, `most` pixels wide or high; empty: the disc has other files
Clip fly(disc::Partition& disc, const std::string& name, float most, const std::atomic<bool>& stop) {
    std::vector<uint8_t> file, textures;
    if (!disc.file("a/" + name, file) || !disc.file("a/" + Figure::texture_file(Bytes(file)) + "-", textures)) return {};
    const auto f = Figure::read(Bytes(file), Bytes(textures));
    const int m = f ? f->motion("W_1") : -1;
    if (m < 0) return {};
    const Figure::Motion& motion = f->motions()[(size_t)m];
    Box box;
    for (float t = motion.from; t <= std::min(motion.to, motion.from + kDashLong) && f->pose(m, t); t++) box.add(f->seen());
    Clip clip;
    if (box.empty() || !draw_clip(*f, m, kDashStep, kDashLong, box, std::min(most / (box.right - box.left), most / (box.top - box.bottom)), stop, clip)) return {};
    return clip;
}

std::unique_ptr<Walker> draw_walker(disc::Partition& disc, const Role& role, const std::atomic<bool>& stop) {
    std::vector<uint8_t> file, textures;
    if (!disc.file(std::string("a/") + role.file, file) || !disc.file("a/" + Figure::texture_file(Bytes(file)) + "-", textures)) return nullptr;
    const auto f = Figure::read(Bytes(file), Bytes(textures));
    if (!f) return nullptr;
    for (const char* part : kTakenOff) f->hide(part);
    const int walk = f->motion(std::string(role.prefix) + role.walk), pose = f->motion(std::string(role.prefix) + role.pose);
    if (walk < 0 || pose < 0) return nullptr;
    // one frame for all pictures, so that the figure does not jump
    Box box;
    for (const auto& [m, most] : {std::pair{walk, kWalkLong}, {pose, kPoseLong}}) {
        const Figure::Motion& motion = f->motions()[(size_t)m];
        for (float t = motion.from; t <= std::min(motion.to, motion.from + most); t++) {
            if (!f->pose(m, t)) return nullptr;
            box.add(f->seen());
        }
    }
    if (box.empty()) return nullptr;
    const float scale = std::min({std::max(kScale, kLeastTall / (box.top - box.bottom)), (kFigureTall - 1) / (box.top - box.bottom), (kFigureWide - 1) / (box.right - box.left)});
    auto w = std::make_unique<Walker>();
    if (!draw_clip(*f, walk, kWalkStep, kWalkLong, box, scale, stop, w->walk) || !draw_clip(*f, pose, kPoseStep, kPoseLong, box, scale, stop, w->pose)) return nullptr;
    w->wide = (float)w->walk.pictures[0].w;
    w->tall = (float)w->walk.pictures[0].h;
    w->low = std::clamp(-box.bottom * scale, 0.0f, w->tall / 2);
    return w;
}

void put(std::string& s, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) s += (char)(v >> shift);
}
void put(std::string& s, float v) { put(s, std::bit_cast<uint32_t>(v)); }

void put(std::string& s, const Picture& p) {
    put(s, (uint32_t)p.w);
    put(s, (uint32_t)p.h);
    const std::vector<uint32_t>& v = p.pixels;
    const auto run = [&](size_t i) {
        size_t n = 1;
        while (i + n < v.size() && v[i + n] == v[i]) n++;
        return n;
    };
    for (size_t i = 0; i < v.size();) {
        if (const size_t n = run(i); n > 2) {
            put(s, kRun | (uint32_t)n);
            put(s, v[i]);
            i += n;
            continue;
        }
        size_t to = i;
        while (to < v.size() && run(to) <= 2) to++;
        put(s, (uint32_t)(to - i));
        for (; i < to; i++) put(s, v[i]);
    }
}

void put(std::string& s, const Clip& c) {
    put(s, c.frames);
    put(s, (uint32_t)c.loops);
    put(s, (uint32_t)c.pictures.size());
    for (const Picture& p : c.pictures) put(s, p);
}

// Reads a file made by pack from the front to the back.
struct Reader {
    const Bytes& b;
    uint64_t at = 0;
    uint32_t number() {
        at += 4;
        return b.u32(at - 4);
    }
    float real() { return std::bit_cast<float>(number()); }

    bool picture(Picture& p) {
        p.w = (int)number();
        p.h = (int)number();
        if (p.w < 1 || p.h < 1 || p.w > (int)kFigureWide || p.h > (int)kFigureTall) return false;
        const size_t all = (size_t)p.w * (size_t)p.h;
        p.pixels.reserve(all);
        while (p.pixels.size() < all) {
            const uint32_t head = number(), n = head & ~kRun;
            if (!n || n > all - p.pixels.size() || !b.has(at, head & kRun ? 1 : n, 4)) return false;
            if (head & kRun) p.pixels.insert(p.pixels.end(), n, number());
            else for (uint32_t i = 0; i < n; i++) p.pixels.push_back(number());
        }
        return true;
    }
    bool clip(Clip& c) {
        c.frames = real();
        c.loops = number() != 0;
        const uint32_t n = number();
        if (!(c.frames >= 1 && c.frames <= 4096) || !n || n > kMostPictures) return false;
        for (uint32_t i = 0; i < n; i++)
            if (!picture(c.pictures.emplace_back())) return false;
        return true;
    }
};

std::filesystem::path path_of(const std::string& s) { return (const char8_t*)s.c_str(); }

}  // namespace

const Picture& Clip::at(float frame) const {
    const float f = loops ? std::fmod(std::max(frame, 0.0f), frames) : std::clamp(frame, 0.0f, frames);
    return pictures[std::min((size_t)(f / frames * (float)pictures.size()), pictures.size() - 1)];
}

std::string pack(const Walker& w, uint64_t key) {
    std::string s;
    for (const uint32_t v : {kMagic, kVersion, (uint32_t)(key >> 32), (uint32_t)key}) put(s, v);
    put(s, w.low);
    put(s, w.walk);
    put(s, w.pose);
    return s;
}

std::unique_ptr<Walker> unpack(const Bytes& file, uint64_t key) {
    Reader r{file};
    if (r.number() != kMagic || r.number() != kVersion || r.number() != (uint32_t)(key >> 32) || r.number() != (uint32_t)key) return nullptr;
    auto w = std::make_unique<Walker>();
    w->low = r.real();
    if (!r.clip(w->walk) || !r.clip(w->pose) || file.bad()) return nullptr;
    w->wide = (float)w->walk.pictures[0].w;
    w->tall = (float)w->walk.pictures[0].h;
    return w->low >= 0 && w->low <= w->tall ? std::move(w) : nullptr;
}

int cast_size() { return kCount; }

// written beside it first: a file that is there is whole
static void keep(const std::string& folder, const std::string& file, const std::string& all) {
    const std::filesystem::path to = path_of(file), beside = path_of(file + ".new");
    std::error_code e;
    std::filesystem::create_directories(path_of(folder), e);
    std::ofstream out(beside, std::ios::binary);
    out.write(all.data(), (std::streamsize)all.size());
    out.close();
    if (out) std::filesystem::rename(beside, to, e);
    if (!out || e) std::filesystem::remove(beside, e);
}

std::unique_ptr<Walker> make_walker(disc::Partition& disc, int number, const std::string& folder, const std::atomic<bool>& stop) {
    const Role& role = number == kFlying ? kFlyer : kCast[number];
    // the game, and its file for this figure by place and size: another disc has its own pictures
    uint8_t id[8];
    uint64_t start = 0;
    uint32_t size = 0;
    if (!disc.read(0, sizeof id, id) || !disc.find(std::string("a/") + role.file, start, size)) return nullptr;
    std::string all(id, id + sizeof id);
    all += "\n" + std::to_string(start) + "\n" + std::to_string(size) + "\n" + role.walk + "\n" + role.pose;
    const uint64_t key = key_of(all.data(), all.size());
    if (folder.empty()) return draw_walker(disc, role, stop);

    const std::string to = folder + "/" + role.file;
    {
        std::ifstream in(path_of(to), std::ios::binary);
        const std::vector<uint8_t> kept{std::istreambuf_iterator<char>(in), {}};
        if (auto w = unpack(Bytes(kept), key)) return w;
    }
    auto w = draw_walker(disc, role, stop);
    if (w) keep(folder, to, pack(*w, key));
    return w;
}

std::unique_ptr<Backdrop> make_backdrop(disc::Partition& disc, const std::string& folder, const std::atomic<bool>& stop) {
    uint8_t id[4];
    std::vector<uint8_t> packed, title;
    std::string error;
    if (!disc.read(0, sizeof id, id)) return nullptr;
    const std::string country = id[3] == 'K' ? "kr" : id[3] == 'J' ? "jp" : "us";
    if (!disc.file("lyt/title.bin." + country, packed) || !wii::unpack_lz(packed, title, error)) return nullptr;
    const std::string logo = country == "kr" ? "logo_img_Korean" : country == "jp" ? "logo_img" : "logo_img_e";
    auto b = std::make_unique<Backdrop>();
    for (const auto& [to, name] : {std::pair<Picture&, std::string>{b->sky, "t_sora_02"}, {b->hills, "t_yama"}, {b->clouds, "t_kumo"}, {b->logo, logo}})
        if (!picture(packed_file(Bytes(title), "arc/timg/" + name + ".tpl"), 0, to)) return nullptr;
    b->logo = enlarged(b->logo, 3);  // it is small for a large screen
    if (std::vector<uint8_t> icons; disc.file("wicon.tpl", icons)) {
        constexpr uint32_t kHeart = 60;
        const uint32_t cross = id[3] == 'P' ? 360 : id[3] == 'K' ? 363 : 347;
        if (picture(Bytes(icons), cross, b->cross)) b->cross = enlarged(b->cross, 4);
        for (uint32_t i = 0; i < b->hearts.size(); i++)
            if (picture(Bytes(icons), kHeart + i, b->hearts[i])) b->hearts[i] = enlarged(b->hearts[i], 3);
    }
    if (std::vector<uint8_t> font; disc.file("font/papermarioset_EU.bfn", font)) {
        const std::string file = folder + "/lettering.ttf";  // also for the first page of the next start, and for Android
        std::string kept;
        if (std::ifstream in(path_of(file), std::ios::binary); in && !folder.empty()) kept.assign(std::istreambuf_iterator<char>(in), {});
        b->lettering = lettering(Bytes(font), kept);
        if (!folder.empty() && !b->lettering.empty() && b->lettering != kept) keep(folder, file, b->lettering);
    }
    b->dash = fly(disc, "FRY_dash", kDashWide, stop);
    return b;
}

Studio::Studio(std::shared_ptr<disc::Partition> disc, std::string folder, For what) : disc_(std::move(disc)), folder_(std::move(folder)), for_(what), thread_([this] { work(); }) {}

Studio::~Studio() {
    {
        const std::scoped_lock lock(mutex_);
        stop_ = true;
    }
    wanted_.notify_all();
    thread_.join();
}

std::shared_ptr<const Backdrop> Studio::backdrop() {
    const std::scoped_lock lock(mutex_);
    return backdrop_;
}

std::shared_ptr<const Walker> Studio::flyer() {
    const std::scoped_lock lock(mutex_);
    return flyer_;
}

std::shared_ptr<const Hearts> Studio::hearts() {
    const std::scoped_lock lock(mutex_);
    return hearts_;
}

std::vector<std::shared_ptr<const Clip>> Studio::pixls() {
    const std::scoped_lock lock(mutex_);
    if (!std::exchange(pixls_wanted_, true)) wanted_.notify_all();
    return pixls_;
}

std::shared_ptr<const Walker> Studio::next(Queue& from) {
    const std::scoped_lock lock(mutex_);
    if (from.empty()) return nullptr;
    auto w = std::move(from.front());
    from.pop_front();
    wanted_.notify_all();
    return w;
}

// one more picture for each of the hearts; false: they have all of them
bool add_hearts(disc::Partition& disc, const Backdrop& b, std::unique_ptr<HeartArt>& art, Hearts& to) {
    const auto as_in_the_menu = [&] {
        for (size_t i = 0; i < to.size(); i++) to[i].pictures = {b.hearts[i]};
        return false;
    };
    if (!art) {
        std::vector<uint8_t> models, textures;
        if (disc.file("eff/effdata.dat", models)) disc.file("eff/effdata.tpl", textures);
        art = std::make_unique<HeartArt>(Bytes(models), Bytes(textures), kHeartWide, kHeartTall);
        for (Clip& c : to) c.frames = kHeartTurn, c.loops = true;
        return art->good() || as_in_the_menu();
    }
    const size_t done = to[0].pictures.size();
    auto next = art->at(kHeartTurn * (float)done / kHeartPictures);
    if (next[0].pixels.empty()) return as_in_the_menu();
    for (size_t i = 0; i < to.size(); i++) to[i].pictures.push_back(std::move(next[i]));
    return done + 1 < kHeartPictures;
}

// Some are hardly to be seen when they stand still.
static bool solid(const Picture& p) {
    size_t some = 0, full = 0;
    for (const uint32_t c : p.pixels) some += c >> 24 > 32, full += c >> 24 > 200;
    return 2 * full > some;
}

// From those that everybody knows: they are kept in files, so they are there at once.
void Studio::work_for_menu() {
    std::vector<int> who;
    for (int i = 0; i < kKept; i++)
        if (!flies(i)) who.push_back(i);
    std::shuffle(who.begin(), who.end(), std::mt19937(std::random_device()()));
    int made = 0;
    for (size_t i = 0; i < who.size() && made < kStanding + 2 && !stop_; i++) {
        std::shared_ptr<Walker> w = make_walker(*disc_, who[i], folder_, stop_);
        if (!w || !solid(w->pose.at(0))) continue;
        for (Picture& p : w->pose.pictures) number(p);
        const std::scoped_lock lock(mutex_);
        (made++ < kStanding ? row_ : guests_).push_back(std::move(w));
    }
}

void Studio::work() {
    platform::set_thread_name("pages");
    const platform::LowPriority low;
    std::shared_ptr<Backdrop> b = make_backdrop(*disc_, folder_, stop_);
    if (!b) {
        LOG("[setup] the title's pictures cannot be read");
        return;
    }
    for (Picture* p : {&b->sky, &b->hills, &b->clouds, &b->logo, &b->cross}) number(*p);
    for (Picture& p : b->hearts) number(p);
    for (Picture& p : b->dash.pictures) number(p);
    std::unique_lock lock(mutex_);
    backdrop_ = b;
    if (for_ == For::Menu) {
        lock.unlock();
        return work_for_menu();
    }
    using Clock = std::chrono::steady_clock;
    int row = 0, again = 0, guest = kCount / 2;  // the guests come from the other half, so nobody is there twice at once
    int known = 0, failed = 0, made = 0, pixl = 0;
    bool others = false;
    Clock::time_point rest{};
    std::unique_ptr<HeartArt> art;
    auto hearts = std::make_shared<Hearts>();
    while (!stop_ && failed < kCount) {
        Queue* const to = row_.size() < kRowAhead ? &row_ : guests_.size() < kGuestsAhead ? &guests_ : nullptr;
        const bool flying = made == kFlyerAfter;
        const bool turn = !flying && (!to || others);  // the others come in turn with the figures that had to be drawn
        if (turn && pixls_wanted_ && pixl < (int)std::size(kPixls)) {
            others = false;
            lock.unlock();
            auto c = std::make_shared<Clip>(fly(*disc_, kPixls[pixl++], kPixlWide, stop_));
            for (Picture& p : c->pictures) number(p);
            lock.lock();
            if (!c->pictures.empty()) pixls_.push_back(std::move(c));
            continue;
        }
        if (turn && !hearts_) {  // one more picture of them
            others = false;
            lock.unlock();
            const bool more = add_hearts(*disc_, *b, art, *hearts);
            lock.lock();
            if (more) continue;
            for (Clip& c : *hearts)
                for (Picture& p : c.pictures) number(p);
            hearts_ = std::move(hearts);
            art = nullptr;
            continue;
        }
        if (!to && !flying) {
            wanted_.wait(lock);
            continue;
        }
        made++;
        const bool draws = flying || to == &guests_ || known < kAtOnce || Clock::now() >= rest;
        const int who = flying ? kFlying : to == &guests_ ? std::exchange(guest, (guest + 1) % kCount) : draws ? std::exchange(row, (row + 1) % kCount) : std::exchange(again, (again + 1) % known);
        const uint64_t start = platform::thread_cpu_us(pthread_self());
        lock.unlock();
        std::shared_ptr<Walker> w = make_walker(*disc_, who, who < kKept ? folder_ : "", stop_);
        if (w)
            for (Clip* c : {&w->walk, &w->pose})
                for (Picture& p : c->pictures) number(p);
        else if (!stop_) LOG("[setup] %s cannot be drawn", (flying ? kFlyer : kCast[who]).file);
        const uint64_t took = platform::thread_cpu_us(pthread_self()) - start;
        if (draws) rest = Clock::now() + kRest * std::chrono::microseconds(took);
        others = made > kFlyerAfter && took > kQuickUs;
        if (w) w->pixl = !flying && flies(who);
        lock.lock();
        if (w && who == known && who < kKept) known++;
        failed = w ? 0 : failed + 1;
        if (flying) flyer_ = std::move(w);
        else if (w) to->push_back(std::move(w));
    }
}

}  // namespace art
