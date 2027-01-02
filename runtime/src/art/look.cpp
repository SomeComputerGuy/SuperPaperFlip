#include "look.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ranges>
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

constexpr uint32_t kMagic = 0x53504C4B, kVersion = 2, kRun = 0x80000000;
constexpr int kFigureFiner = 2;                   // times as large as the game's, where they are redrawn: a figure is this tall on a 4K screen
constexpr float kScale = 6;                        // pixels for one of the game's units
constexpr float kLeastTall = 125;                  // small ones are drawn larger
constexpr int kHeartWide = 120, kHeartTall = 105, kHeartRim = 2, kHeartsAcross = 16;  // pixels; pictures beside each other in the sheet
constexpr int kHeartPoses = (int)kHeartTurn;       // the game makes 60 pictures a second too
constexpr size_t kRowAhead = 16, kGuestsAhead = 2;  // a page is full at once
constexpr int kKnown = 32;                         // so many of the cast everybody knows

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
constexpr const char* kPixls[kPixlCount] = {"FRY_infom", "FRY_bakudan", "FRY_slit", "FRY_hummr", "FRY_throw", "FRY_mekri", "FRY_mini", "FRY_hipat", "FRY_count", "FRY_dash", "FRY_move", "FRY_pkyrn"};
constexpr const char* kMarioPoses[] = {"mario_S_1", "mario_T_6", "mario_P_1", "mario_E_4", "mario_I_1", "mario_AC_1", "mario_AC_2", "mario_AC_5", "mario_AC_7"};  // in the menu
constexpr Role kFlyer = {"e_jigen", "", "S_2", "W_2"};  // with his cape spread
// What they do when the row stops: up to kMostPoses of these that they have, by the first line that their file's name begins with.
constexpr size_t kMostPoses = 4;
constexpr struct {
    std::string_view file, motions;
} kPoses[] = {
    {"p_mario", "M_3 D_6 N_1B T_2"}, {"p_peach", "M_3 D_5 N_1B T_2"}, {"p_kuppa_w", "E_9 E_8 E_3 T_12"}, {"p_kuppa", "Q_1 M_3 N_10A A_3B"}, {"p_luigi", "M_3 D_6 O_1 T_13"},
    {"p_dot_", "J_1"}, {"p_w_peach", "D_2 T_1D D_7 T_1"}, {"e_dark_luigi", "Q_1 K_1 P_1 D_5"}, {"e_2D_manera", "A_2 B_3 T_2 O_3 B_2"}, {"e_dmen", "Q_1 A_2c K_1 A_3c"},
    {"e_ddtas", "Q_1 K_1 T_2 N_1"}, {"e_smrb", "A_2a T_2 Q_1 K_1"}, {"e_smr", "Q_1 A_2b D_2 K_1"}, {"e_kamek", "Q_1 K_1 A_2B N_1"}, {"e_jugemu", "Q_1 S_2 K_1 N_1"},
    {"e_borodo", "Q_1 K_1 O_2 A_1"}, {"e_kamere_bom", "Q_1 K_1 S_3 N_1"}, {"e_kamere", "Q_1 F_1D A_1 N_1"}, {"e_mat", "N_1 Y_1"}, {"e_hana_", "D_1 K_1 N_1 T_1"},
    {"e_tyusan", "D_1 T_1"}, {"e_moa", "D_1 T_1"}, {"e_paid", "D_1 K_1 T_1 N_1"}, {"e_churant", "D_1 K_1 T_1 N_1"}, {"e_stonemet", "K_1 D_1"}, {"e_heiho_p", "Q_1 A_3 A_1"},
    {"e_karon", "Q_1 K_1 N_1 A_3"}, {"e_dmnyan", "Q_1 K_1 T_2 N_1"}, {"e_ptnyan", "Q_1 K_1 T_2 N_1"}, {"e_flnyan", "Q_1 K_1 T_2 N_1"},
    {"n_nasta", "O_8a O_7 O_6a T_2"}, {"n_machi_dearle", "P_3 M_1a O_1 T_2"}, {"n_machi_c_dearle", "P_3 M_1a O_1 T_2"}, {"n_machi_oryouri", "O_1 A_2A T_3 T_2"},
    {"n_machi_c_oryouri", "O_1 A_2A T_3 T_2"}, {"n_machi_girl", "O_3b O_4b O_2b T_3"}, {"n_machi_shop", "O_1 G_1A G_1B T_1"}, {"n_machi_c_shop", "O_1 G_1A G_1B T_1"},
    {"n_machi_mount", "S_3 T_2 T_3"}, {"n_stg2_mist", "O_1 M_1b T_2 TW_1_a"}, {"n_sundale", "O_1 M_1b T_2 TW_1_a"}, {"n_rebear", "O_1 M_1b T_2 TW_1_a"},
    {"n_angel_", "D_1 O_1 Y_1B T_2"}, {"n_angeko", "H_2 T_7 T_6 T_2"}, {"n_kami", "O_4b T_2 O_6 O_1"}, {"n_dokan", "O_2a T_3 T_2"}, {"n_stg6_tono", "O_3b O_2b T_2"},
    {"n_enma", "H_4 M_1d H_3"}, {"n_stg7_fate", "S_3 O_1 T_3 T_2"}, {"n_stg7_devil", "H_1 T_2 S_6 T_4"}, {"n_stg7_achrn", "O_2 O_1 T_1"}, {"n_stg1_chief", "P_3 T_1"},
    {"n_stg1_monban", "T_2 S_5 S_4 T_1"}, {"n_stg1_dearle", "I_1b T_1"}, {"n_stg5_hiroshi", "O_1 S_2B T_2B T_3"}, {"n_stg5_genjin_", "O_1 T_3 D_2 T_1"},
    {"n_stg5_taiin", "O_1 O_2 T_3 T_2"}, {"n_stg4_tamara", "K_1 T_2 S_2 T_3"}, {"n_starl", "H_1 T_4 T_3"}, {"n_nokonoko", "T_1 T_3 A_1"}, {"n_utyu", "H_2 H_3a T_1"},
    {"n_noko_2", "Q_1 K_1 X_1 T_1"}, {"n_stg2_syuuzin", "K_1 T_2"}, {"n_G_ang", "H_1 Y_1B T_2 T_1"},
    {"FRY_", "O_2 N_1 T_1"}, {"e_kmoon_g", "K_1 T_1 N_1"}, {"e_", "Q_1 K_1 T_1 N_1 X_1"}, {"n_", "H_1 O_1 O_3b O_2b O_2 T_3 T_2 T_1"},
};
// Written out by hand: the library's searches take more steps than compilers allow here.
consteval bool all_pose() {
    for (const Role& role : kCast) {
        bool found = false;
        for (const auto& p : kPoses) {
            size_t n = 0;
            while (n < p.file.size() && role.file[n] == p.file[n]) n++;
            if ((found = n == p.file.size())) break;
        }
        if (!found) return false;
    }
    return true;
}
static_assert(all_pose());
constexpr std::string_view kFlights = "W_1 O_3c O_7a O_7b O_7c";  // as Flying has them
// parts that the game shows only at times: an item's hat, and the sprout of its sixth chapter
constexpr const char* kTakenOff[] = {"Sp_boushi", "Kinome"};

std::unique_ptr<Walker> make(disc::Partition& disc, const Larger& larger, const std::string& name, const std::string& prefix, const std::string& walk, const std::string& pose, std::string_view poses = {}, size_t most = 0) {
    std::vector<uint8_t> file, textures;
    if (!disc.file("a/" + name, file) || !disc.file("a/" + Figure::texture_file(Bytes(file)) + "-", textures)) return nullptr;
    auto w = std::make_unique<Walker>();
    w->figure = Figure::read(Bytes(file));
    if (!w->figure) return nullptr;
    for (const char* part : kTakenOff) w->figure->hide(part);
    const auto clip = [&](const std::string& of, Clip& to) {
        to.motion = w->figure->motion(of);
        if (to.motion < 0) return false;
        const Figure::Motion& m = w->figure->motions()[(size_t)to.motion];
        to.from = m.from, to.frames = std::max(1.0f, m.to - m.from), to.loops = m.loops;
        return true;
    };
    if (!clip(prefix + walk, w->walk) || !clip(prefix + pose, w->pose)) return nullptr;
    std::vector<int> motions = {w->walk.motion, w->pose.motion};
    for (const auto one_name : std::views::split(poses, ' ')) {
        Clip one;
        if (w->poses.size() == most || !clip(prefix + std::string(one_name.begin(), one_name.end()), one)) continue;
        w->poses.push_back(one);
        motions.push_back(one.motion);
    }
    if (!w->figure->prepare(Bytes(textures), motions, 2, w->box, w->sheet, larger, kFigureFiner)) return nullptr;
    const float tall = w->box.top - w->box.bottom, wide = w->box.right - w->box.left;
    const float scale = std::min({std::max(kScale, kLeastTall / tall), kFigureTall / tall, kFigureWide / wide});
    w->wide = wide * scale, w->tall = tall * scale;
    w->low = std::clamp(-w->box.bottom * scale, 0.0f, w->tall / 2);
    return w;
}

void put(std::string& s, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) s += (char)(v >> shift);
}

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

struct Reader {
    const Bytes& b;
    uint64_t at = 0;
    uint32_t number() {
        at += 4;
        return b.u32(at - 4);
    }
    bool picture(Picture& p) {
        p.w = (int)number();
        p.h = (int)number();
        if (p.w < 1 || p.h < 1 || p.w > kMostSheet || p.h > kMostSheet) return false;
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
};

std::filesystem::path path_of(const std::string& s) { return (const char8_t*)s.c_str(); }

}  // namespace

float Clip::at(float frame) const { return from + (loops ? std::fmod(std::max(frame, 0.0f), frames) : std::clamp(frame, 0.0f, frames)); }

// written beside it first: a file that is there is whole
static void keep(const std::string& folder, const std::string& file, const std::string& all) {
    static std::atomic<unsigned> writes{0};
    const std::filesystem::path to = path_of(file), beside = path_of(file + ".new" + std::to_string(writes++));
    std::error_code e;
    std::filesystem::create_directories(path_of(folder), e);
    std::ofstream out(beside, std::ios::binary);
    out.write(all.data(), (std::streamsize)all.size());
    out.close();
    if (out) std::filesystem::rename(beside, to, e);
    if (!out || e) std::filesystem::remove(beside, e);
}

static std::string kept(const std::string& file) {
    std::ifstream in(path_of(file), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::unique_ptr<Walker> make_walker(disc::Partition& disc, int number, const Larger& larger) {
    const Role& role = number == kFlying ? kFlyer : kCast[number];
    if (number == kFlying) {
        auto w = make(disc, larger, role.file, role.prefix, role.walk, role.pose, kFlights, std::string_view::npos);
        return w && w->poses.size() == kLowers + 1 ? std::move(w) : nullptr;
    }
    const auto poses = std::ranges::find_if(kPoses, [&](const auto& p) { return std::string_view(role.file).starts_with(p.file); });
    auto w = make(disc, larger, role.file, role.prefix, role.walk, role.pose, poses->motions, kMostPoses);
    if (w) w->pixl = flies(number);
    return w;
}

// The Pure Hearts, one pose after the other: with all of them it takes seconds, and figures are wanted in between.
class HeartMaker {
public:
    HeartMaker(disc::Partition& disc, const std::string& folder, const Larger& larger) : folder_(folder), file_(folder + (larger ? "/hearts-redrawn" : "/hearts")) {
        std::vector<uint8_t> models, textures;
        if (!disc.file("eff/effdata.dat", models) || !disc.file("eff/effdata.tpl", textures)) return;
        art_ = std::make_unique<HeartArt>(Bytes(models), Bytes(textures), kHeartWide, kHeartTall, larger);
        key_ = key_of(models.data(), models.size()) ^ art_->textures();
        const std::string all = folder.empty() ? "" : kept(file_);
        const Bytes b((const uint8_t*)all.data(), all.size());
        Reader r{b};
        if (r.number() == kMagic && r.number() == kVersion && r.number() == (uint32_t)(key_ >> 32) && r.number() == (uint32_t)key_ && r.picture(hearts_->sheet) && !b.bad()) {
            art_ = nullptr;
            return;
        }
        Picture& sheet = hearts_->sheet;
        sheet.w = kHeartsAcross * (kHeartWide + 2 * kHeartRim);
        sheet.h = (2 * kHeartPoses + kHeartsAcross - 1) / kHeartsAcross * (kHeartTall + 2 * kHeartRim);
        sheet.pixels.assign((size_t)sheet.w * (size_t)sheet.h, 0);
    }
    bool step() {  // false: it was the last one, or none was left
        if (!art_) return false;
        const HeartArt::Pictures now = art_->good() ? art_->at((float)done_) : HeartArt::Pictures{};
        if (now.own.pixels.empty()) return hearts_->sheet = {}, false;
        Picture& sheet = hearts_->sheet;
        for (const bool tint : {false, true}) {
            const Place to = Hearts::at((float)done_, tint);
            for (int line = 0; line < kHeartTall; line++)
                std::copy_n(&(tint ? now.tint : now.own).pixels[(size_t)(line * kHeartWide)], kHeartWide, &sheet.pixels[(size_t)((int)to.y + line) * (size_t)sheet.w + (size_t)to.x]);
        }
        if (++done_ < kHeartPoses) return true;
        std::string all;
        for (const uint32_t v : {kMagic, kVersion, (uint32_t)(key_ >> 32), (uint32_t)key_}) put(all, v);
        put(all, sheet);
        if (!folder_.empty()) keep(folder_, file_, all);
        return false;
    }
    std::unique_ptr<Hearts> take() { return hearts_->sheet.w ? std::move(hearts_) : nullptr; }

private:
    const std::string folder_, file_;
    uint64_t key_ = 0;
    std::unique_ptr<Hearts> hearts_ = std::make_unique<Hearts>();
    std::unique_ptr<HeartArt> art_;
    int done_ = 0;
};

Place Hearts::at(float frame, bool tint) {
    const int i = 2 * ((int)std::fmod(std::max(0.0f, frame), kHeartTurn) % kHeartPoses) + tint;
    return {(float)(i % kHeartsAcross * (kHeartWide + 2 * kHeartRim) + kHeartRim), (float)(i / kHeartsAcross * (kHeartTall + 2 * kHeartRim) + kHeartRim), kHeartWide, kHeartTall};
}

static std::vector<uint8_t> read_icons(disc::Partition& disc) {
    std::vector<uint8_t> icons;
    return disc.file("wicon.tpl", icons) ? icons : std::vector<uint8_t>();
}

static void read_cross(disc::Partition& disc, const Bytes& icons, const Larger& larger, Picture& to) {
    uint8_t id[4];
    if (!disc.read(0, sizeof id, id)) return;
    if (picture(icons, id[3] == 'P' ? 360 : id[3] == 'K' ? 363 : 347, larger, 4, to) && !larger) to = enlarged(to, 4);
}

std::unique_ptr<Backdrop> make_backdrop(disc::Partition& disc, const std::string& folder, const Larger& larger) {
    uint8_t id[4];
    std::vector<uint8_t> packed, title;
    std::string error;
    if (!disc.read(0, sizeof id, id)) return nullptr;
    const std::string country = id[3] == 'K' ? "kr" : id[3] == 'J' ? "jp" : "us";
    if (!disc.file("lyt/title.bin." + country, packed) || !wii::unpack_lz(packed, title, error)) return nullptr;
    const std::string logo = country == "kr" ? "logo_img_Korean" : country == "jp" ? "logo_img" : "logo_img_e";
    auto b = std::make_unique<Backdrop>();
    for (const auto& [to, name] : {std::pair<Picture&, std::string>{b->sky, "t_sora_02"}, {b->hills, "t_yama"}, {b->clouds, "t_kumo"}, {b->logo, logo}})
        if (!picture(packed_file(Bytes(title), "arc/timg/" + name + ".tpl"), 0, larger, 4, to)) return nullptr;
    if (!larger) b->logo = enlarged(b->logo, 3);  // it is small for a large screen
    if (std::vector<uint8_t> room; disc.file("map/aa4_01.bin", packed) && wii::unpack_lz(packed, room, error)) picture(packed_file(Bytes(room), "./dvd/bg/aa4_01_00.tpl"), 0, larger, 4, b->gloom);
    if (std::vector<uint8_t> files; disc.file("win/jp/filesel.tpl", files)) {  // every disc has this one
        constexpr uint32_t kFrame = 24, kPale = 0xFFFFFF, kViolet = 0xFF4F021E;
        if (picture(Bytes(files), kFrame, b->frame)) {  // grey, and what is black there adds nothing
            b->frame.smaller.clear();
            b->hole = b->frame;
            for (uint32_t& p : b->hole.pixels) p = p & 0xFF ? kViolet : 0xFF000000;
            for (uint32_t& p : b->frame.pixels) p = (p & 0xFF) << 24 | kPale;
        }
    }
    if (const std::vector<uint8_t> icons = read_icons(disc); !icons.empty()) {
        constexpr uint32_t kHeart = 60;
        read_cross(disc, Bytes(icons), larger, b->cross);
        for (uint32_t i = 0; i < kPureHearts; i++) {
            Picture one, &all = b->hearts;
            const bool there = picture(Bytes(icons), kHeart + i, larger, 4, one);
            if (there && !larger) one = enlarged(one, 3);
            if (!there || one.w != one.h || (i && one.w != all.h)) {
                all = {};
                break;
            }
            if (!i) all.w = kPureHearts * one.w, all.h = one.h, all.pixels.resize((size_t)all.w * (size_t)all.h);
            for (int line = 0; line < one.h; line++) std::copy_n(&one.pixels[(size_t)(line * one.w)], one.w, &all.pixels[(size_t)(line * all.w + (int)i * one.w)]);
        }
    }
    if (std::vector<uint8_t> font; disc.file("font/papermarioset_EU.bfn", font)) {
        const std::string file = folder + "/lettering.ttf";  // also for the first page of the next start, and for Android
        const std::string before = folder.empty() ? "" : kept(file);
        b->lettering = lettering(Bytes(font), before);
        if (!folder.empty() && !b->lettering.empty() && b->lettering != before) keep(folder, file, b->lettering);
    }
    b->dash = make(disc, larger, "FRY_dash", "", "W_1", "W_1");
    return b;
}

Studio::Studio(std::shared_ptr<disc::Partition> disc, std::string folder, For what, Larger larger) : disc_(std::move(disc)), folder_(std::move(folder)), for_(what), larger_(std::move(larger)), thread_([this] { work(); }) {}

std::shared_ptr<Studio> Studio::open(std::shared_ptr<disc::Partition> disc, std::string folder, For what, Larger larger) {
    return {new Studio(std::move(disc), std::move(folder), what, std::move(larger)), [](Studio* s) { std::thread([s] { delete s; }).detach(); }};
}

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

std::vector<std::shared_ptr<const Walker>> Studio::pixls() {
    const std::scoped_lock lock(mutex_);
    if (!std::exchange(pixls_wanted_, true)) wanted_.notify_all();
    return pixls_;
}

std::vector<int> Studio::shared() {
    const std::scoped_lock lock(mutex_);
    std::vector<int> all;
    if (const Backdrop* b = backdrop_.get()) {
        for (const Picture* p : {&b->sky, &b->hills, &b->clouds, &b->logo, &b->hearts, &b->gloom, &b->frame, &b->hole, &b->cross}) all.push_back(p->id);
        if (b->dash) all.push_back(b->dash->sheet.id);
    }
    if (flyer_) all.push_back(flyer_->sheet.id);
    if (hearts_) all.push_back(hearts_->sheet.id);
    for (const auto& p : pixls_) all.push_back(p->sheet.id);
    return all;
}

std::shared_ptr<const Walker> Studio::next(Queue& from) {
    const std::scoped_lock lock(mutex_);
    if (from.empty()) return nullptr;
    auto w = std::move(from.front());
    from.pop_front();
    wanted_.notify_all();
    return w;
}

// Some are hardly to be seen when they stand still.
static bool solid(const Picture& p) {
    size_t some = 0, full = 0;
    for (const uint32_t c : p.pixels) some += c >> 24 > 32, full += c >> 24 > 200;
    return 2 * full > some;
}

// It stands still in the menu: something of it is to be seen in the first picture of its pose.
static bool stands(Walker& w) { return solid(w.sheet) && w.figure->pose(w.pose.motion, w.pose.at(0)) && !w.figure->seen().empty(); }

// For the row Mario between Pixls, for the sides enemies that everybody knows; others each time.
void Studio::work_for_menu(std::shared_ptr<const Backdrop> b) {
    std::vector<std::string> pixls(std::begin(kPixls), std::end(kPixls)), poses(std::begin(kMarioPoses), std::end(kMarioPoses));
    std::vector<int> enemies;
    for (int i = 0; i < kKnown; i++)
        if (std::string_view(kCast[i].file).starts_with("e_")) enemies.push_back(i);
    std::mt19937 chance{std::random_device()()};
    size_t pixl = 0, mario = 0, enemy = 0;
    const auto next = [&](auto& of, size_t& at) {  // each of them once, then again in another order, but never one twice in a row
        if (at % of.size() == 0) {
            const auto last = of.back();
            std::shuffle(of.begin(), of.end(), chance);
            if (of.front() == last) std::swap(of.front(), of.back());
        }
        return of[at++ % of.size()];
    };
    const size_t all = pixls.size() + poses.size() + enemies.size();
    size_t place = 0, failed = 0;
    std::unique_lock lock(mutex_);
    while (!stop_) {
        // first those that are shown, then as many for the next change
        const size_t sets = row_.size() < kStanding || guests_.size() < kGuestsAhead ? 1 : 2;
        if (sets == 2 || failed == all) backdrop_ = b;
        Queue* const to = row_.size() < sets * kStanding ? &row_ : guests_.size() < sets * kGuestsAhead ? &guests_ : nullptr;
        if (!to || failed == all) {
            wanted_.wait(lock);
            failed = 0;
            continue;
        }
        lock.unlock();
        std::shared_ptr<Walker> w;
        if (to == &guests_) w = make_walker(*disc_, next(enemies, enemy), larger_);
        else if (place == kStanding / 2) {
            const std::string pose = next(poses, mario);
            w = make(*disc_, larger_, "p_mario", "", pose, pose);
        } else {
            const std::string name = next(pixls, pixl);
            w = make(*disc_, larger_, name, "", "W_1", "W_1");
        }
        const bool good = w && stands(*w);
        lock.lock();
        failed = good ? 0 : failed + 1;
        if (!good) continue;
        if (to == &row_) place = (place + 1) % kStanding;
        w->sheet.id = ++last_id_;
        to->push_back(std::move(w));
    }
}

void Studio::work() {
    platform::set_thread_name("pages");
    const platform::LowPriority low;
    std::shared_ptr<Backdrop> b;
    if (for_ == For::Menu) {
        b = std::make_shared<Backdrop>();
        read_cross(*disc_, Bytes(read_icons(*disc_)), larger_, b->cross);
    } else b = make_backdrop(*disc_, folder_, larger_);
    if (!b) {
        LOG("[setup] the title's pictures cannot be read");
        failed_ = true;
        return;
    }
    for (Picture* p : {&b->sky, &b->hills, &b->clouds, &b->logo, &b->cross, &b->hearts, &b->gloom, &b->frame, &b->hole}) p->id = ++last_id_;
    if (b->dash) b->dash->sheet.id = ++last_id_;
    if (for_ == For::Menu) return work_for_menu(std::move(b));
    int row = 0, guest = kCount / 2;  // the guests come from the other half, so nobody is there twice at once
    int failed = 0;
    size_t pixl = 0;
    bool flyer = false, hearts = false;
    std::unique_ptr<HeartMaker> maker;
    std::unique_lock lock(mutex_);
    while (!stop_ && failed < kCount) {
        Queue* const to = for_ == For::Calm ? nullptr : row_.size() < kRowAhead ? &row_ : guests_.size() < kGuestsAhead ? &guests_ : nullptr;
        if (to || !flyer) {
            const bool flying = !to;
            const int who = flying ? kFlying : to == &guests_ ? std::exchange(guest, (guest + 1) % kCount) : std::exchange(row, (row + 1) % kCount);
            lock.unlock();
            std::shared_ptr<Walker> w = make_walker(*disc_, who, larger_);
            if (!w) LOG("[setup] %s cannot be read", (flying ? kFlyer : kCast[who]).file);
            lock.lock();
            failed = w || flying ? 0 : failed + 1;
            if (w) w->sheet.id = ++last_id_;
            if (flying) flyer = true, flyer_ = std::move(w);
            else if (w) to->push_back(std::move(w));
        } else if (!backdrop_) {
            backdrop_ = b;  // now the first picture is complete
        } else if (pixls_wanted_ && pixl < std::size(kPixls)) {
            lock.unlock();
            std::shared_ptr<Walker> w = make(*disc_, larger_, kPixls[pixl++], "", "W_1", "W_1");
            lock.lock();
            if (!w) continue;
            w->sheet.id = ++last_id_;
            pixls_.push_back(std::move(w));
        } else if (!hearts) {
            lock.unlock();
            if (!maker) maker = std::make_unique<HeartMaker>(*disc_, folder_, larger_);
            const bool more = maker->step();
            std::shared_ptr<Hearts> h = more ? nullptr : maker->take();
            lock.lock();
            if (more) continue;
            hearts = true;
            maker = nullptr;
            if (h) h->sheet.id = ++last_id_;
            hearts_ = std::move(h);
        } else wanted_.wait(lock);
    }
    backdrop_ = b;
}

}  // namespace art
