// SPDX-License-Identifier: MPL-2.0
#include "captions.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <mutex>

#include "runtime.h"

namespace captions {
namespace {

struct Rule {
    std::string_view sound;  // the beginning of its name, without SFX_
    const char* text;
};
// The first that fits counts.
constexpr Rule kRules[] = {
    // warnings
    {"SYS_3D_GAGE_ALARM", "sound_gauge"},
    {"SYS_PINCH", "sound_low_hp"}, {"SYS_DANGER", "sound_low_hp"},
    {"SYS_100DAN_COUNT", "sound_countdown"}, {"I_AC_COUNT_DOWN", "sound_countdown"}, {"MINIGAME_COUNT", "sound_countdown"},
    // enemies
    {"E_PANSY_SING", "sound_singing"},
    {"E_GORON_MOVE", "sound_rolling"}, {"E_KORON_MOVE", "sound_rolling"}, {"EVT_KORON_MOVE", "sound_rolling"}, {"EVT_MANY_CORON_MOVE", "sound_rolling"},
    {"E_DOSSUN_CRUSH", "sound_thud"}, {"E_KORON_CRASH", "sound_thud"}, {"EVT_KORON_FALL", "sound_thud"},
    {"E_KILLERGUN", "sound_shot"}, {"E_MKILLERGUN", "sound_shot"}, {"E_KOURASHOOTER_KICK", "sound_shot"}, {"E_KOURASHOOTER_FIRE", "sound_shot"},
    {"E_KILLER_EXPLOSION", "sound_explosion"}, {"E_MKILLER_EXPLOSION", "sound_explosion"}, {"E_KOURASHOOTER_EXPLO", "sound_explosion"}, {"E_DOMUNYAN_BOMB", "sound_explosion"}, {"E_CAMEREBOM2_EXPLOSION", "sound_explosion"}, {"E_DODON_BOMB", "sound_explosion"},
    {"E_CAMEREBOM_BOMB_ON", "sound_fuse"}, {"E_NINJA_BOMB_FUSE", "sound_fuse"}, {"E_NINJA_BOMB_FIRE", "sound_explosion"},
    {"E_POISONPAKKUN", "sound_breath"}, {"E_ICEPAKKUN", "sound_breath"}, {"E_TESHITA_BREATH", "sound_breath"}, {"E_JUGEM_TAKEOUT", "sound_enemy_ready"},
    {"E_BANKEN_VOICE", "sound_barking"}, {"E_BIG_BANKEN_VOICE", "sound_barking"}, {"EVT_BIGBANKEN_VOICE", "sound_barking"},
    {"E_BANKEN_EAT", "sound_eating"}, {"EVT_DEKABANKEN_EAT", "sound_eating"},
    {"E_KARON_CRUMBLE", "sound_bones_fall"}, {"E_KARON_UNITE", "sound_bones_rise"},
    {"E_KAMEKU_MAGIC", "sound_magic"}, {"E_MAHOU", "sound_magic"},
    {"E_OOMEDAMA_LASER", "sound_laser"}, {"E_PHOTON", "sound_laser"},
    {"E_BIGSAMURAI_QUAKE", "sound_rumbling"}, {"E_BIGSAMURAI_LANDING", "sound_thud"}, {"E_BIGSAMURAI_FIRE", "sound_fire"}, {"E_BIGSAMURAI_JUMP", nullptr},
    {"E_BORUBOI_SOUND", "sound_noise"}, {"E_WANWAN_LANDING", "sound_thud"}, {"E_3WANWAN_LANDING", "sound_thud"}, {"E_KOOPA_FLAME", "sound_fire"},
    {"E_SHINEMON_CHARGE", "sound_enemy_ready"}, {"E_KUMO_CHARGE", "sound_enemy_ready"}, {"E_MANMO_READY", "sound_enemy_ready"},
    {"E_SHINEMON_DASH", "sound_enemy_dash"}, {"E_MANMO_DASH", "sound_enemy_dash"},
    {"E_ENEMY_DIE", "sound_enemy_beaten"}, {"E_BIGGESO_DEAD", "sound_enemy_beaten"},
    {"E_DAMAGE_KUPPAFIRE", nullptr}, {"E_DAMAGE_HONO", nullptr},
    // bosses
    {"BS_LRB_MISILE_BOMB", "sound_explosion"}, {"BS_LRB_BOMB_IN", "sound_explosion"}, {"BS_LRB_EYE_BEAM", "sound_laser"}, {"BS_LRB_NOSE_MISILE", "sound_shot"}, {"BS_LRB_SUIKOMI", "sound_suction"}, {"BS_LRB_DEATH", "sound_explosion"},
    {"BS_LRB_OSITUBUSI", "sound_thud"}, {"BS_LRB_EAR_BLINK", "sound_enemy_ready"}, {"BS_CMK_CAMERA1", "sound_camera"}, {"BS_CMK_TONGUE_GO", "sound_attack"}, {"BS_CMK_EAT", "sound_eating"}, {"BS_CMK_PAKU", "sound_eating"},
    {"BS_MONELA_MONEY_FALL", "sound_coins"}, {"BS_MONELA_MONEY_LANDING", "sound_coins"}, {"BS_MONELA_MONEY_WAVE", "sound_coins"}, {"BS_MONELA_MONEY_THROW", "sound_attack"},
    {"BS_HANA_EXPLOSION", "sound_explosion"}, {"BS_HANA_TUTA_ATTACK", "sound_attack"}, {"BS_HANA_CUTTER_FRY", "sound_attack"},
    {"BS_SLRB_H_CUTTER_FLY", "sound_attack"}, {"BS_SLRB_HAND_ATTACK", "sound_attack"}, {"BS_SLRB_DEATH", "sound_explosion"},
    {"BS_SINI_COLD_BREATH", "sound_breath"}, {"BS_SINI_TURARA_SHAKE", "sound_rattling"}, {"BS_SINI_TURARA_BREAK", "sound_breaking"}, {"BS_SINI_ICE_CANON", "sound_shot"}, {"BS_SINI_SAKEBI", "sound_roar"},
    {"BS_ZIGEN_ANKOKU_SHOOT", "sound_shot"}, {"BS_ZIGEN_ANKOKU_BOMB", "sound_explosion"}, {"BS_ZIGEN_DASH", "sound_enemy_dash"}, {"BS_ZIGEN_MINIANKOKU_THROW", "sound_attack"},
    {"BS_DMNL_BEAM1", "sound_laser"}, {"BS_DMNL_S_JUMP_ROCKON", "sound_target"}, {"BS_BEAM_ROCKON", "sound_target"}, {"BS_DMNL_S_JUMP_LANDING", "sound_thud"}, {"BS_DMNL_BIG_HAND_LANDING", "sound_thud"}, {"BS_DMNL_LANDING", "sound_thud"},
    {"BS_DDN_BLOCK_THROW", "sound_attack"}, {"BS_DDN_BLOCK_BREAK", "sound_breaking"}, {"BS_DDN_CRASH_LANDING", "sound_thud"}, {"BS_DDN_LANDING", "sound_thud"}, {"BS_DDN_RUN", "sound_enemy_dash"}, {"BS_DDN_ONARA_START", "sound_fart"},
    {"BS_DMN_MAGIC_THROW", "sound_magic"}, {"BS_DMN_MAGIC_RECITE", "sound_magic"}, {"BS_DMN_FLAME_BOMB", "sound_explosion"}, {"BS_DMN_FLAME1", "sound_fire"}, {"BS_DMN_SNAP", "sound_snap"}, {"BS_DMN_APPEAR", "sound_enemy_appears"},
    {"BS_ZNB_VOICE", "sound_roar"}, {"BS_ZNB_BITE", "sound_attack"},
    // the level
    {"MOBJ_BLOCK_STRIKE", nullptr}, {"MOBJ_BLOCK_ITEM", "sound_item_out"}, {"MOBJ_BLOCK_BREAK", "sound_breaking"}, {"MOBJ_LOCK_OPEN", "sound_unlock"}, {"MOBJ_LOCK_UNOPEN", "sound_locked"},
    {"MOBJ_DOKAN_BORN", "sound_appears"}, {"MOBJ_RED_SWITCH_APEAR", "sound_appears"}, {"MOBJ_SAVE_BLOCK_APPEAR", "sound_appears"}, {"MOBJ_PALING_BORN", "sound_barrier"}, {"MAP_PALING_BORN", "sound_barrier"}, {"MOBJ_BEAN_GROW", "sound_grows"},
    {"MOBJ_SWITCH_RIDE", "sound_switch"}, {"MOBJ_RED_SWITCH", "sound_switch"}, {"MOBJ_BLUE_SWITCH", "sound_switch"}, {"MOBJ_LIGHT_SWITCH", "sound_switch"}, {"MOBJ_BLOCK_SWITCH", "sound_switch"}, {"MAP_SWITCH", "sound_switch"}, {"MAP_WALL_SWITCH", "sound_switch"}, {"MAP_TRACK_LEVER", "sound_switch"}, {"MAP_TRACK_SWITCH", "sound_switch"}, {"MAP_STG7_REVER", "sound_switch"}, {"EVT_LEVER", "sound_switch"},
    {"ITEM_LEAP_KEY", "sound_key"}, {"EVT_TAMARA_KEY", "sound_key"}, {"EVT_HIROSHI_KEY", "sound_key"},
    {"MAP_STG7_ELEVATOR", "sound_elevator"}, {"MAP_MACHI_ELEVATOR_MOVE", "sound_elevator"}, {"MAP_ELEVATOR_DOOR", "sound_elevator"}, {"MAP_LIFT", "sound_elevator"}, {"EVT_LIFT_QUAKE", "sound_rumbling"},
    {"MAP_NUMBERBLOCK_NG", "sound_wrong"}, {"MAP_FLOOR_TRAP", "sound_trap"}, {"MAP_FLOOR_BREAK", "sound_breaking"}, {"MAP_FLOOR_OPEN", "sound_trap"}, {"MAP_PITFALL", "sound_trap"}, {"MAP_PINFALL", "sound_trap"}, {"MAP_FRAME_TRAP", "sound_trap"}, {"EVT_PITFALL", "sound_trap"},
    {"MAP_ELECTRIC", "sound_electricity"}, {"MAP_ELECTRO", "sound_electricity"}, {"MAP_DENKI", "sound_electricity"}, {"EVT_ZUNBABA_BIRIBIRI", "sound_electricity"}, {"MAP_UZUMAKI", "sound_whirlpool"},
    {"MAP_ROCK_BREAK", "sound_breaking"}, {"MAP_BLOCK_BREAK", "sound_breaking"}, {"MAP_STONE_FALL", "sound_thud"}, {"MAP_STONE_MOVE", "sound_stone"}, {"MAP_BLOCK_MOVE", "sound_stone"}, {"MAP_STAR_DOOR_APPEAR", "sound_door_appears"}, {"MAP_DOOR_APPEAR", "sound_door_appears"}, {"MAP_BLUEBLOCK_APPEAR", "sound_appears"}, {"MAP_WARP_APPEAR", "sound_appears"}, {"MAP_RADDER_BORN", "sound_appears"},
    {"MAP_KOOPA_QUAKE", "sound_rumbling"}, {"MAP_CATSLE_BOMB", "sound_explosion"}, {"MAP_CATDOOR_FAULT", "sound_wrong"}, {"MAP_CONBINI_CHIME", "sound_bell"}, {"MAP_TAMARA_SHOT", "sound_shot"}, {"MAP_TAMARA_SOS", "sound_alarm"}, {"MAP_TREE_SHAKE", "sound_rustling"}, {"MAP_DEADWOOD_BURN", "sound_fire"},
    // scenes
    {"EVT_CORRECT", "sound_correct"}, {"EVT_QUIZ_7_SEIKAI", "sound_correct"}, {"EVT_FAULT", "sound_wrong"}, {"EVT_QUIZ_FAULT", "sound_wrong"}, {"EVT_REDMAN_QUIZ_NG", "sound_wrong"}, {"EVT_ENMA_PHONE", "sound_phone"},
    {"EVT_KEITAI_SEARCH", nullptr}, {"EVT_WC_DOOR_KNOCK", "sound_knocking"}, {"EVT_STG7_WC_DOOR_KNOCK", "sound_knocking"}, {"EVT_DOOR_RATTLE", "sound_rattling"}, {"EVT_WC_WATER", "sound_flush"}, {"EVT_TOILETWATER", "sound_flush"},
    {"EVT_APPLAUSE", "sound_applause"}, {"EVT_DRUMROLL_END", nullptr}, {"EVT_DRUMROLL", "sound_drums"}, {"EVT_GONG", "sound_gong"}, {"MINI_START_GONG", "sound_gong"}, {"EVT_LAST_BELL", "sound_bell"}, {"EVT_OPEN_ZAWA", "sound_crowd"}, {"EVT_OPEN_KUTIBUE", "sound_whistling"},
    {"EVT_OPN_KOOPA_CHEER", "sound_cheering"}, {"EVT_OPN_CHEER", "sound_cheering"}, {"EVT_SANDEL_OUEN", "sound_cheering"}, {"EVT_OPN_TESITA_SCREAM", "sound_scream"}, {"EVT_V_DLUIGI_LAUGH", "sound_laughing"}, {"EVT_CMK_CRY", "sound_crying"},
    {"EVT_ZUNBABA_VOICE", "sound_roar"}, {"EVT_ZUNBABA_ERROR", "sound_alarm"}, {"EVT_ENMA_THUNDER", "sound_thunder"}, {"EVT_GRASS_MOVE", "sound_rustling"}, {"EVT_KENKA", "sound_fight"}, {"EVT_HAE", "sound_flies"}, {"EVT_3_ADV_BOMB_FIRE", "sound_fuse"}, {"EVT_3_ADV_BOMB1", "sound_explosion"},
    {"EVT_PEACH_EAT", "sound_eating"}, {"EVT_TAMARA_EAT", "sound_eating"}, {"EVT_TAMARA_HUNGRY", "sound_stomach"}, {"EVT_STG5_DDN_HUNGRY", "sound_stomach"}, {"EVT_DEMEN_SNAP", "sound_snap"}, {"EVT_NASTA_MAGIC", "sound_magic"}, {"EVT_DEMEN_MAGIC", "sound_magic"}, {"EVT_HELWANWAN_BREATH", "sound_breath"}, {"EVT_HELWANWAN_FIRE", "sound_fire"},
    {"EVT_WORLD_BREAK", nullptr}, {"EVT_BREAK_PUREHEART", nullptr}, {"EVT_BRIDGE", "sound_appears"}, {"EVT_STAGE_DOOR_APPEAR", "sound_door_appears"}, {"EVT_MAP_DOOR_APPEAR", "sound_door_appears"}, {"EVT_NEXTDOOR_APPEAR", "sound_door_appears"}, {"EVT_NYANDOOR_APPEAR", "sound_door_appears"}, {"EVT_ELEVATOR_APPEAR", "sound_appears"}, {"EVT_STAIR", "sound_appears"}, {"EVT_PILLAR_APPEAR", "sound_appears"}, {"EVT_GOAL_BLOCK_APPEAR", "sound_appears"}, {"EVT_4_BLOCK_APPEAR", "sound_appears"}, {"EVT_BLOCK_APPEAR", "sound_appears"}, {"EVT_DOKAN_MAKE", "sound_appears"}, {"EVT_OFF_LIFT", "sound_appears"}, {"EVT_KEY", nullptr},
    {"EVT_LOCK", nullptr}, {"MINI_CARD", nullptr}, {"F_BOMB_FIRE", nullptr}, {"I_THUNDER", nullptr},
};
// Parts of a name that say the same wherever they are; only for the level, scenes and enemies.
constexpr Rule kWords[] = {
    {"_EXPLOSION", "sound_explosion"}, {"_QUAKE", "sound_rumbling"}, {"ZINARI", "sound_rumbling"}, {"DOOR_OPEN", "sound_door_opens"}, {"DOOR_MINI_OPEN", "sound_door_opens"}, {"DOOR_MINI_CLOSE", "sound_door_closes"}, {"OPEN_DOOR", "sound_door_opens"}, {"OPEN_WC", "sound_door_opens"}, {"DOOR_CLOSE", "sound_door_closes"}, {"CLOSE_DOOR", "sound_door_closes"},
    {"MAP_100DOOR_OPEN", "sound_door_opens"}, {"MAP_CATDOOR_OPEN", "sound_door_opens"}, {"MAP_TILEDOOR_OPEN", "sound_door_opens"}, {"MAP_TILEDOOR_CLOSE", "sound_door_closes"}, {"MAP_DOOR8_OPEN", "sound_door_opens"}, {"MAP_DOOR8_CLOSE", "sound_door_closes"}, {"LATTICE_FALL", "sound_barrier"},
    {"GLASS_BREAK", "sound_breaking"}, {"_BREAK", "sound_breaking"}, {"ENEMY_APPEAR", "sound_enemy_appears"},
};
constexpr std::string_view kEnemyAttacks[] = {"_ATTACK", "_THROW", "_SWING", "_SYURIKEN_NAGE", "_BITE", "_TUKI", "_HAKIDASU", "_WAVE"};

constexpr auto kStays = std::chrono::milliseconds(1800);
constexpr size_t kMost = 4;
constexpr float kFar = 1.6f, kAside = 0.35f;  // of half the picture's width, from its middle
constexpr uint32_t kView = 0x54, kProjection = 0x94;

using Clock = std::chrono::steady_clock;
struct Shown {
    Caption caption;
    Clock::time_point until;
};
std::mutex g_mutex;
std::vector<Shown> g_shown;

float number(uint32_t at) { return std::bit_cast<float>(ld32(at)); }

// Where in the picture's width a place of the level is: -1 at the left edge, 1 at the right one.
float across(uint32_t position, uint32_t camera) {
    float p[3], at[4], x = 0, w = 0;
    for (uint32_t k = 0; k < 3; k++) p[k] = number(position + 4 * k);
    for (uint32_t k = 0; k < 3; k++) {
        const uint32_t row = camera + kView + 16 * k;
        at[k] = number(row) * p[0] + number(row + 4) * p[1] + number(row + 8) * p[2] + number(row + 12);
    }
    at[3] = 1;
    for (uint32_t k = 0; k < 4; k++) x += number(camera + kProjection + 4 * k) * at[k], w += number(camera + kProjection + 48 + 4 * k) * at[k];
    return w > 0 ? x / w : 0;
}

}  // namespace

const char* text_for(std::string_view sound) {
    if (!sound.starts_with("SFX_")) return nullptr;
    sound.remove_prefix(4);
    for (const Rule& r : kRules)
        if (sound.starts_with(r.sound)) return r.text;
    const bool enemy = sound.starts_with("E_") || sound.starts_with("BS_");
    if (!enemy && !sound.starts_with("MAP_") && !sound.starts_with("EVT_") && !sound.starts_with("MOBJ_")) return nullptr;
    for (const Rule& r : kWords)
        if (sound.find(r.sound) != sound.npos) return r.text;
    if (enemy && std::ranges::any_of(kEnemyAttacks, [&](std::string_view w) { return sound.find(w) != sound.npos; })) return "sound_attack";
    return nullptr;
}

void heard(uint32_t name, uint32_t position, uint32_t camera) {
    if (!name) return;
    const char* const text = text_for((const char*)ppc_ptr(name));
    if (!text) return;
    const float x = position && camera ? across(position, camera) : 0;
    if (!(std::fabs(x) <= kFar)) return;
    const Caption caption{text, x < -kAside ? -1 : x > kAside ? 1 : 0};
    const std::lock_guard<std::mutex> lock(g_mutex);
    const auto same = std::ranges::find_if(g_shown, [&](const Shown& s) { return s.caption.text == text; });
    const Clock::time_point until = Clock::now() + kStays;
    if (same != g_shown.end()) *same = {caption, until};
    else g_shown.push_back({caption, until});
    if (g_shown.size() > kMost) g_shown.erase(g_shown.begin());
}

std::vector<Caption> now() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    std::erase_if(g_shown, [t = Clock::now()](const Shown& s) { return s.until <= t; });
    std::vector<Caption> all;
    for (const Shown& s : g_shown) all.push_back(s.caption);
    return all;
}

}  // namespace captions
