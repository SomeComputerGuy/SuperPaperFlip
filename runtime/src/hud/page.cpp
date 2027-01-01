// SPDX-License-Identifier: MPL-2.0
#include "page.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <unordered_map>

#include "../system/item_names.h"
#include "../system/mods.h"
#include "chapter.h"
#include "map.h"
#include "work.h"

namespace hud {

namespace {

constexpr float kWide = 1240, kTall = 1080, kEdge = 24, kGap = 16, kRound = 16;
constexpr float kHeadTall = 96, kRowTall = 104, kButtonsTall = 152, kSmallField = 212, kStages = 116;
constexpr float kText = 56, kName = 46, kSmall = 34, kWordTall = 32;
constexpr float kGround = 0.1f, kPlate = 0.2f, kChosen = 0.5f;  // how bright: the panel wears where a still picture shines
constexpr uint32_t kLetters = 0xE6E6E6, kFaint = 0x9A9A9A, kHp = 0xD84848, kScore = 0x4C8CE0;
// by chapter; the first one is for all that is in none
constexpr uint32_t kColours[] = {0x8C8C9C, 0x58B858, 0xB070D0, 0xE0A040, 0x5080E0, 0xC08050, 0xD05858, 0x60C0D0, 0x707080};
constexpr float kHeld = 0.92f, kOpens = 0.15f, kArmed = 4, kVeil = 0.12f, kLongestVeil = 0.6f;  // seconds
constexpr size_t kMostTexts = 1000;

constexpr int kFirstPixl = 221, kPixls = 11, kFirstCharacter = 216;
constexpr int kDrinkIcon = 124, kMenuIcon = 14, kCardIcon = 134, kNextIcon = 94;  // of wicon.bin: a Shroom Shake, "+", a Catch Card, the Crystal Ball

// The names of the places in the towns: room, door it was entered by (null: any other), key of the message
constexpr struct { const char *room, *door, *key; } kTowns[] = {
    {"mac_01", nullptr, "place_town_03"}, {"mac_02", "dokan_2", "place_town_02_out"}, {"mac_02", "dokan_3", "place_town_tw"}, {"mac_02", "doa6_l", "place_town_tw"},
    {"mac_02", "doa8_l", "place_town_tw"}, {"mac_02", "doa9_l", "place_town_tw"}, {"mac_02", "doa10_l", "place_town_tw"}, {"mac_02", "doa11_l", "place_town_tw"},
    {"mac_02", "doa12_l", "place_town_tw"}, {"mac_02", "doa13_l", "place_town_tw"}, {"mac_02", nullptr, "place_town_02"}, {"mac_03", nullptr, "place_town_kagami"},
    {"mac_04", nullptr, "place_town_b1"}, {"mac_05", "dokan_2", "place_town_b2_out"}, {"mac_05", nullptr, "place_town_b2"}, {"mac_06", nullptr, "place_town_01_out"},
    {"mac_07", nullptr, "place_town_b1_out"}, {"mac_09", nullptr, "place_town_01"}, {"mac_11", nullptr, "place_town_ura_03"}, {"mac_12", "dokan_2", "place_town_ura_02_out"},
    {"mac_12", "doa6_l", "place_town_ura_tw"}, {"mac_12", nullptr, "place_town_ura_02"}, {"mac_14", nullptr, "place_town_ura_b1"}, {"mac_15", "dokan_2", "place_town_ura_b2_out"},
    {"mac_15", nullptr, "place_town_ura_b2"}, {"mac_16", nullptr, "place_town_ura_01_out"}, {"mac_17", nullptr, "place_town_ura_b1_out"}, {"mac_19", nullptr, "place_town_ura_01"}};

std::string place_key(const char* room, const char* door, const Figures& f) {
    if (f.chapter) return "place_stg" + std::to_string(f.chapter) + '_' + std::to_string(f.part);
    if (!strncmp(room, "dan_", 4)) return "dungeon_001";
    for (const auto& t : kTowns)
        if (!strcmp(t.room, room) && (!t.door || !strcmp(t.door, door))) return t.key;
    return "";
}

uint32_t shade(uint32_t colour, float bright) { return mix(0, colour, bright); }
bool in(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }
Rect inset(const Rect& r, float by) { return {r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by}; }

struct Button {
    enum What : uint8_t { Filter, Cards, CardPage, Next, Room, Chapter, Character, Pixls, Items, GameMenu, Settings, Pixl, Item, Close, kWhats } what = Close;
    int value = 0;
    bool operator==(const Button&) const = default;
};
constexpr const char* kButtons[Button::kWhats] = {"filter", "cards", "cards_page", "next", "room", "chapter", "character", "pixls", "items", "menu", "settings", "pixl", "item", "close"};
std::string name(const Button& b) { return kButtons[b.what] + (b.value ? "." + std::to_string(b.value) : ""); }

}  // namespace

struct LevelPage::Body {
    From from;
    RoomMap room;
    ChapterMap chapter;
    Choices choices;
    uint32_t signs() const { return ~choices.hidden; }
    bool stage_things = false;                // the row of numbers has some to show
    int card_page = 0;
    std::map<int, std::string> fortunes;      // the fortune teller's texts, once they were read
    bool fortunes_asked = false;
    bool whole = false;                       // the room's map shows all of it, not what is around the player
    bool large = false, was_large = false;    // the chapter's map is the large one; as it is drawn
    float veil = 0, veiled = 0;               // over both maps while they change places

    // of now
    Plan plan;
    State s{};
    float unit = 1, wide = kWide, tall = kTall;  // of the design; it grows with a display of another shape
    uint32_t colour = 0;
    std::vector<Piece> pieces;
    std::vector<std::pair<Button, Rect>> buttons;

    std::optional<Button> held;
    bool on_it = false;                       // the finger is still where it was put down
    enum List : uint8_t { None, OfPixls, OfItems, OfCards, OfNext } open = None, seen = None;
    float opened = 0;
    int armed = -1;                           // the place in the bag whose item is used with the next tap
    int16_t armed_item = 0;
    float armed_for = 0;

    std::map<std::string, std::string, std::less<>> names;  // of the running game, by key; "#" and a number: of an item
    int texts_from = 0;
    std::vector<std::string> texts;
    std::unordered_map<std::string, int> known_texts;
    std::unordered_map<int, ImagePtr> icons;
    Work work{"level page"};                  // the last one: its thread ends before anything else goes

    explicit Body(From f) : from(std::move(f)), room(from.signs), chapter(from.file, [this](art::Sign which) { return room.sign(which); }) {}

    // ---- names and pictures
    const std::string& named(const std::string& key, auto&& ask) {
        std::string& known = names[key];
        if (known.empty()) known = ask();
        return known;
    }
    const std::string& message(const std::string& key) { return named(key, [&] { return from.message(key); }); }
    const std::string& item_name(int item) { return named('#' + std::to_string(item), [&] { return from.name(item); }); }
    ImagePtr icon(int which) {
        const auto [i, is_new] = icons.try_emplace(which);
        if (is_new)
            work.run([this, which]() -> std::function<void()> {
                ImagePtr made = image_of(from.icons(which));
                return [this, which, made] { icons[which] = made; };
            });
        return i->second;
    }
    ImagePtr item_icon(int item) { return icon(from.icon(item)); }

    // ---- pieces, in the design's measure
    Piece& put(Piece::Kind kind, const Rect& r, float alpha = 1) {
        Piece& p = pieces.emplace_back();
        p.kind = kind, p.x = r.x * unit, p.y = r.y * unit, p.w = r.w * unit, p.h = r.h * unit, p.alpha = alpha;
        return p;
    }
    void plate(const Rect& r, uint32_t rgb, float bright, float alpha = 1, float round = kRound) {
        Piece& p = put(Piece::Plate, r, alpha);
        p.colour = shade(rgb, bright), p.size = round * unit;
    }
    void picture(const ImagePtr& image, const Rect& r, float alpha = 1) {
        if (!image) return;
        const float times = std::min(r.w / (float)image->w, r.h / (float)image->h), w = times * (float)image->w, h = times * (float)image->h;
        Piece& p = put(Piece::Picture, {r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}, alpha);
        p.image = image, p.which = (int)image->id;
    }
    void text(std::string_view s, const Rect& r, float size, uint32_t rgb = kLetters, int align = 0, float alpha = 1) {
        if (s.empty()) return;
        const auto [i, is_new] = known_texts.try_emplace(std::string(s), texts_from + (int)texts.size());
        if (is_new) texts.emplace_back(s);
        Piece& p = put(Piece::Text, r, alpha);
        p.which = i->second, p.colour = rgb, p.size = size * unit, p.align = align;
    }
    void word(Word w, const Rect& r, float size, uint32_t rgb = kLetters, int align = 0, float alpha = 1) {
        Piece& p = put(Piece::Words, r, alpha);
        p.which = (int)w, p.colour = rgb, p.size = size * unit, p.align = align;
    }
    // What `draw` puts there is a button. While it is held it is a little smaller.
    void button(const Button& b, const Rect& r, auto&& draw) {
        const size_t from_here = pieces.size();
        draw();
        buttons.push_back({b, r});
        if (!held || *held != b || !on_it) return;
        const float x = (r.x + r.w / 2) * unit, y = (r.y + r.h / 2) * unit;
        for (size_t i = from_here; i < pieces.size(); i++) {
            Piece& p = pieces[i];
            p.x = lerp(x, p.x, kHeld), p.y = lerp(y, p.y, kHeld), p.w *= kHeld, p.h *= kHeld, p.size *= kHeld;
        }
    }

    // ---- the page
    void head() {
        const Figures& f = plan.figures;
        float x = kEdge;
        if (f.chapter) {
            const Rect tag{x, kEdge, 180, kHeadTall};
            plate(tag, colour, kChosen);
            text(std::to_string(f.chapter) + '-' + std::to_string(f.part), tag, kText);
            x += tag.w + kGap;
        }
        const std::string& name = message(place_key(plan.room, s.door, f));
        text(floor() ? name + "  " + message("dungeon_002") + ' ' + std::to_string((floor() - 1) % 100 + 1) : name, {x, kEdge, filters(wide - kEdge) - kGap - x, kHeadTall}, kName, kLetters, -1);
    }
    // What the maps show, each kind to be switched off; one that nothing is left of has no button. Returns where the row begins.
    float filters(float right) {
        constexpr float kSide = 92, kBetween = 8;
        const int here = chapter_room(plan.room);
        uint32_t kinds = room.kinds() | (uint32_t)stage_things << (int)art::Sign::Things;
        for (const int one : chapter_open(here, s)) {
            const Counts all = chapter_counts(one, s, choices.spoilers);
            for (size_t i = 0; i < all.size(); i++) kinds |= (uint32_t)(all[i] != 0) << i;
        }
        float x = right;
        const auto next = [&] { return x -= kSide + kBetween, Rect{x + kBetween, kEdge, kSide, kHeadTall}; };
        if (const size_t missing = chapter_cards(here, s).size()) {
            const Rect r = next();
            button({Button::Cards}, r, [&] {
                plate(r, colour, open == OfCards ? kChosen : 0.12f);
                picture(icon(kCardIcon), inset(r, 14), open == OfCards ? 1 : 0.45f);
                text(std::to_string(missing), {r.x + 40, r.bottom() - 40, r.w - 46, 36}, kSmall - 2, open == OfCards ? kLetters : kFaint, 1);
            });
        }
        for (const art::Sign one : {art::Sign::Things, art::Sign::Save, art::Sign::Shop, art::Sign::People, art::Sign::Places}) {
            const int i = (int)one;
            if (!(kinds >> i & 1)) continue;
            const Rect r = next();
            button({Button::Filter, i}, r, [&] {
                const bool on = signs() >> i & 1;
                plate(r, colour, on ? 0.35f : 0.12f);
                picture(room.sign(one), inset(r, 14), on ? 1 : 0.25f);
            });
        }
        return x + kBetween;
    }
    void counter(int at, Word what, const std::string& number, uint32_t bar, float full) {
        const float w = (wide - 2 * kEdge - 2 * kGap) / 3, inside = 18;
        const Rect r{kEdge + (float)at * (w + kGap), kEdge + kHeadTall + kGap, w, kRowTall};
        plate(r, colour, kPlate);
        word(what, {r.x + inside, r.y + 6, 110, 44}, kSmall, kFaint, -1);
        text(number, {r.x + inside + 60, r.y + 26, w - 2 * inside - 60, 60}, kText, kLetters, 1);
        if (!bar) return;
        const Rect all{r.x + inside, r.bottom() - 14, w - 2 * inside, 6};
        plate(all, colour, 0.35f, 1, 0), plate({all.x, all.y, all.w * std::clamp(full, 0.0f, 1.0f), all.h}, bar, 0.8f, 1, 0);
    }
    void counters() {
        const Figures& f = plan.figures;
        counter(0, Word::Hp, std::to_string(f.hp) + " / " + std::to_string(f.most_hp), kHp, (float)f.hp / (float)std::max(1, f.most_hp));
        counter(1, Word::Score, std::to_string(f.score) + (f.next_score ? " / " + std::to_string(f.next_score) : ""), kScore, f.next_score ? (float)f.score / (float)f.next_score : 1);
        counter(2, Word::Coins, std::to_string(f.coins), 0, 0);
    }
    // Returns how much of the height they took
    float bosses(const Rect& r) {
        const auto count = std::ranges::count_if(s.bosses, [](const auto& b) { return b.card != 0; });
        if (!choices.boss_hp || !count) return 0;
        const float w = (r.w - (float)(count - 1) * kGap) / (float)count, inside = 18;
        for (int i = 0; i < count; i++) {
            const auto& b = s.bosses[i];
            const Rect at{r.x + (float)i * (w + kGap), r.y, w, kRowTall};
            const std::string number = std::to_string(b.hp) + " / " + std::to_string(b.most_hp);
            const float of_number = 24 * (float)number.size();
            plate(at, colour, kPlate);
            text(item_name(b.card), {at.x + inside, at.y + 14, w - 2 * inside - of_number - 10, 60}, 44, kLetters, -1);
            text(number, {at.x + w - inside - of_number, at.y + 14, of_number, 60}, 44, kLetters, 1);
            const Rect bar{at.x + inside, at.bottom() - 14, w - 2 * inside, 6};
            plate(bar, colour, 0.35f, 1, 0), plate({bar.x, bar.y, bar.w * (float)b.hp / (float)b.most_hp, bar.h}, kHp, 0.8f, 1, 0);
        }
        return kRowTall + kGap;
    }
    // ---- the maps
    Tones tones() const { return {mix(colour, 0, 0.2f), mix(colour, 0xFFFFFF, 0.5f), mix(colour, 0, 0.65f)}; }
    int floor() const { return !strncmp(plan.room, "dan_", 4) ? s.numbers[0] + 1 : 0; }  // of the two Pits: 1 to 200
    // Paper with what is on it, and all of it is a button
    bool field(const Button& b, const Rect& r, const std::vector<Sprite>& all) {
        if (all.empty()) return false;
        buttons.push_back({b, r});
        Piece& clip = put(Piece::Field, r);
        clip.colour = kPaper, clip.size = kRound * unit;
        for (const Sprite& one : all) {
            Piece& p = pieces.emplace_back();
            p.kind = Piece::Picture, p.x = r.x * unit + one.x, p.y = r.y * unit + one.y, p.w = one.w, p.h = one.h, p.alpha = one.alpha, p.count = one.count, p.image = one.image, p.which = (int)one.image->id;
        }
        put(Piece::End, {});
        return true;
    }
    // Rooms that are all alike: a row of numbers. `now`: the place of the player's, or -1
    void stages(const Rect& r, int count, int now, auto&& label, auto&& things) {
        const float gap = count > 12 ? 4 : 10, w = (r.w - gap * (float)(count - 1)) / (float)count;
        for (int i = 0; i < count; i++) {
            const Rect at{r.x + (float)i * (w + gap), r.y, w, r.h};
            plate(at, colour, i == now ? kChosen + 0.15f : i < now ? 0.12f : 0.25f, 1, 8);
            text(std::to_string(label(i)), {at.x + 2, at.y + 8, w - 4, r.h * 0.42f}, kSmall, i < now ? kFaint : kLetters);
            const bool has = things(i);
            stage_things |= has;
            if (has && signs() >> (int)art::Sign::Things & 1) picture(room.sign(art::Sign::Things), {at.x + 2, at.y + r.h * 0.5f, w - 4, r.h * 0.42f});
        }
    }
    bool stages(const Rect& r) {
        stage_things = false;
        if (const int now = floor()) {  // the chest of each tenth floor
            const int from = now > 100 ? 100 : 0;
            stages(r, 10, (now - from - 1) / 10, [](int i) { return 10 * (i + 1); }, [&](int i) { return i < 9 && !s.flag((uint32_t)(433 + i + (from ? 9 : 0))); });
            return true;
        }
        if (strncmp(plan.room, "wa", 2)) return false;
        const int part = plan.room[2] - '1', first = part ? 1 : 2, number = atoi(plan.room + 4);  // the first room of the first part is the way in
        stages(r, 25, number >= first && number < first + 25 ? number - first : -1, [&](int i) { return 25 * part + i + 1; }, [&](int i) {
            const std::string number = std::to_string(first + i);
            const int one = chapter_room((std::string(plan.room, 4) + (number.size() < 2 ? "0" : "") + number).c_str());
            return one >= 0 && chapter_counts(one, s, choices.spoilers)[(size_t)art::Sign::Things];
        });
        return true;
    }
    void maps(const Rect& r, const std::shared_ptr<const Live>& live, float seconds) {
        if (large != was_large) {
            if ((veil += seconds / kVeil) >= 1) was_large = large, veil = 1, veiled = 0;
        } else if (veil > 0) {
            veiled += seconds;
        }
        const Rect low{r.x, r.bottom() - kStages, r.w, kStages};
        const bool alike = stages(low), rooms = !chapter_page(chapter_room(plan.room)).empty();
        const float below = alike ? kStages : !rooms ? -kGap : was_large ? r.h - kSmallField - kGap : kSmallField;
        const Rect of_room{r.x, r.y, r.w, r.h - below - kGap}, of_chapter{r.x, r.bottom() - below, r.w, below};
        const auto size = [&](float v) { return std::round(v * unit); };
        bool there = field({Button::Room}, of_room, room.show(plan.room, s, live, tones(), size(of_room.w), size(of_room.h), unit, seconds, whole, signs()));
        if (rooms) there &= field({Button::Chapter}, of_chapter, chapter.show(plan.room, s, tones(), size(of_chapter.w), size(of_chapter.h), unit, choices.spoilers, signs()));
        if (large == was_large && veil > 0 && (there || veiled > kLongestVeil)) veil = std::max(0.0f, veil - seconds / kVeil);
        if (veil > 0) plate({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, colour, kGround, veil, 0);
    }
    // One of the row below: a picture with a word
    void key(const Button& b, const Rect& r, bool chosen, Word what, auto&& draw) {
        button(b, r, [&] {
            plate(r, colour, chosen ? kChosen : kPlate);
            draw(Rect{r.x + 8, r.y + 12, r.w - 16, r.h - 64});
            word(what, {r.x + 4, r.bottom() - 48, r.w - 8, 40}, kWordTall);
        });
    }
    void row() {
        constexpr float kHead = 108, kKey = 134, kBetween = 10;
        const float y = tall - kEdge - kButtonsTall;
        float x = kEdge;
        constexpr art::Sign kHeads[] = {art::Sign::Mario, art::Sign::Peach, art::Sign::Bowser, art::Sign::Luigi};
        for (int i = 0; i < 4; i++) {
            if (!(s.characters >> i & 1)) continue;
            const Rect r{x, y, kHead, kButtonsTall};
            button({Button::Character, kFirstCharacter + i}, r, [&] {
                plate(r, colour, s.character == i ? kChosen : kPlate);
                picture(room.sign(kHeads[i]), inset(r, 12));
            });
            x += kHead + kBetween;
        }
        const bool pixls = s.pixls >> 1;
        const bool next_text = chapter_fortune(s) >= 0;
        x = wide - kEdge - (float)(3 + pixls + next_text) * (kKey + kBetween) + kBetween;
        const auto next = [&] {
            const Rect r{x, y, kKey, kButtonsTall};
            x += kKey + kBetween;
            return r;
        };
        if (pixls)
            key({Button::Pixls}, next(), open == OfPixls, Word::Pixls, [&](const Rect& r) {
                const bool with = s.pixl >= kFirstPixl;
                int which = with ? s.pixl : kFirstPixl;
                while (!with && which < kFirstPixl + kPixls - 1 && !(s.pixls >> (which - kFirstPixl + 1) & 1)) which++;
                picture(item_icon(which), r, with ? 1 : 0.4f);
            });
        key({Button::Items}, next(), open == OfItems, Word::Items, [&](const Rect& r) { picture(icon(kDrinkIcon), r); });
        if (next_text) key({Button::Next}, next(), open == OfNext, Word::WhatNext, [&](const Rect& r) { picture(icon(kNextIcon), r); });
        key({Button::GameMenu}, next(), false, Word::GameMenu, [&](const Rect& r) { picture(icon(kMenuIcon), r); });
        key({Button::Settings}, next(), false, Word::Settings, [&](const Rect& r) {
            const float side = std::min(r.w, r.h);
            put(Piece::Settings, {r.x + (r.w - side) / 2, r.y + (r.h - side) / 2, side, side});
        });
    }

    // The Pixls or the items to choose from, over the map
    void list(const Rect& r, float seconds) {
        opened = std::clamp(opened + (open ? seconds : -seconds) / kOpens, 0.0f, 1.0f);
        if (open) seen = open;
        if (armed >= 0 && ((armed_for += seconds) > kArmed || open != OfItems || s.items[armed] != armed_item)) armed = -1;
        if (opened <= 0) return;
        const float a = opened;
        plate(r, colour, 0.14f, a);
        // nothing under it can be touched
        std::erase_if(buttons, [&](const auto& b) { return in(r, b.second.x + b.second.w / 2, b.second.y + b.second.h / 2); });
        const size_t before = buttons.size();
        if (seen == OfNext) advice(r, a);
        else if (seen == OfCards) cards(r, a);
        else choice(r, a);
        if (!open) buttons.resize(before);
    }
    void close(const Rect& at, float a) {
        button({Button::Close}, at, [&] {
            plate(at, colour, 0.3f, a);
            word(Word::Close, inset(at, 10), 44, kLetters, 0, a);
        });
    }
    void choice(const Rect& r, float a) {
        constexpr int kAcross = 4, kDown = 3;
        const float w = (r.w - (kAcross + 1) * kGap) / kAcross, h = (r.h - (kDown + 1) * kGap) / kDown;
        for (int i = 0; i < kAcross * kDown; i++) {
            const Rect at{r.x + kGap + (float)(i % kAcross) * (w + kGap), r.y + kGap + (float)(i / kAcross) * (h + kGap), w, h};
            const Rect of{at.x + 12, at.y + 12, w - 24, h - 74}, below{at.x + 10, at.bottom() - 58, w - 20, 50};
            if (i == kAcross * kDown - 1) {
                close(at, a);
            } else if (seen == OfPixls) {
                if (i >= kPixls || !(s.pixls >> (i + 1) & 1)) continue;
                button({Button::Pixl, kFirstPixl + i}, at, [&] {
                    plate(at, colour, s.pixl == kFirstPixl + i ? kChosen : 0.25f, a);
                    picture(item_icon(kFirstPixl + i), of, a);
                    text(item_name(kFirstPixl + i), below, kSmall + 4, kLetters, 0, a);
                });
            } else if (i < (int)std::size(s.items) && s.items[i] > 0) {
                button({Button::Item, i + 1}, at, [&] {
                    const bool again = armed == i;
                    plate(at, colour, again ? 0.6f : 0.25f, a);
                    picture(item_icon(s.items[i]), of, a);
                    if (again) word(Word::TapAgain, below, kSmall + 4, 0xFFFFFF, 0, a);
                    else text(item_name(s.items[i]), below, kSmall + 4, kLetters, 0, a);
                });
            }
        }
    }
    // The Catch Cards that this part of the story still has
    void cards(const Rect& r, float a) {
        constexpr int kAcross = 4, kDown = 6, kEach = kAcross * kDown - 2;
        const std::vector<int> all = chapter_cards(chapter_room(plan.room), s);
        const int count = ((int)all.size() + kEach - 1) / kEach;
        card_page = count ? card_page % count : 0;
        const float w = (r.w - (kAcross + 1) * kGap) / kAcross, h = (r.h - (kDown + 1) * kGap) / kDown;
        const auto cell = [&](int i) { return Rect{r.x + kGap + (float)(i % kAcross) * (w + kGap), r.y + kGap + (float)(i / kAcross) * (h + kGap), w, h}; };
        for (int i = 0; i < kEach && card_page * kEach + i < (int)all.size(); i++) {
            const Rect at = cell(i);
            const int item = all[(size_t)(card_page * kEach + i)];
            plate(at, colour, 0.22f, a);
            picture(item_icon(item), {at.x + 6, at.y + 8, h - 16, h - 16}, a);
            text(item_name(item), {at.x + h - 4, at.y + 8, w - h - 6, h - 16}, kSmall, kLetters, -1, a);
        }
        if (count > 1) {
            const Rect at = cell(kEach);
            button({Button::CardPage}, at, [&] {
                plate(at, colour, 0.3f, a);
                text(std::to_string(card_page + 1) + " / " + std::to_string(count) + "  >", inset(at, 10), 44, kLetters, 0, a);
            });
        }
        close(cell(kEach + 1), a);
    }
    // What the fortune teller in Flipside would say now, from the disc, in the game's language
    void advice(const Rect& r, float a) {
        if (!fortunes_asked && !message(kNameOfAPlace).empty()) {
            fortunes_asked = true;
            work.run([this, name = message(kNameOfAPlace)]() -> std::function<void()> {
                bool japanese = false;
                auto read = std::make_shared<std::map<int, std::string>>(read_fortunes(name, japanese));
                return [this, read, japanese] {
                    fortunes = *read;
                    for (auto& [i, text] : fortunes)
                        if (japanese) text = from.japanese(text);
                };
            });
        }
        if (const auto i = fortunes.find(chapter_fortune(s)); i != fortunes.end()) {
            text(i->second, {r.x + 60, r.y + 40, r.w - 120, r.h - 200}, 50, kLetters, 0, a);
            if (!pieces.empty() && !i->second.empty()) pieces.back().kind = Piece::Paragraph;
        }
        close({r.x + r.w / 2 - 180, r.bottom() - 124, 360, 100}, a);
    }
    // Each language has a folder; the one that the game reads has this text for the place.
    static constexpr const char* kNameOfAPlace = "place_town_02";
    std::map<int, std::string> read_fortunes(const std::string& place, bool& japanese) const {
        std::map<int, std::string> out;
        for (const std::string folder : {"JP", "KR", "UK", "US", "GE", "FR", "SP", "IT"}) {
            japanese = folder == "JP";
            const auto texts_of = [&](const char* name, auto&& take) {
                std::vector<uint8_t> file;
                if (!from.file("msg/" + folder + '/' + name, file)) return;
                const std::string_view all((const char*)file.data(), file.size());
                for (size_t at = 0; at < all.size();) {
                    const size_t end = all.find('\0', at), last = end == all.npos ? end : all.find('\0', end + 1);
                    if (last == all.npos) return;
                    take(all.substr(at, end - at), all.substr(end + 1, last - end - 1));
                    at = last + 1;
                }
            };
            bool is_it = false;
            texts_of("global.txt", [&](std::string_view key, std::string_view text) {
                if (key == kNameOfAPlace) is_it = (japanese ? item_names::from_japanese(item_names::plain(text, true)) : item_names::plain(text)) == place;
            });
            if (!is_it) continue;
            constexpr std::string_view kKey = "fortune_teller_";
            texts_of("machi.txt", [&](std::string_view key, std::string_view text) {
                if (!key.starts_with(kKey)) return;
                std::string one = item_names::plain(text, japanese), line;
                for (const char c : one)
                    if (c != '\n') line += c;
                    else if (!line.empty() && line.back() != ' ' && !japanese) line += ' ';
                out[atoi(std::string(key.substr(kKey.size())).c_str())] = line;
            });
            break;
        }
        return out;
    }

    void draw(const std::shared_ptr<const Live>& live, float seconds) {
        pieces.clear(), buttons.clear();
        if (texts.size() > kMostTexts) texts_from += (int)texts.size(), texts.clear(), known_texts.clear();
        plate({0, 0, wide, tall}, colour, kGround, 1, 0);
        head(), counters();
        const float top = kEdge + kHeadTall + kGap + kRowTall + kGap, bottom = tall - kEdge - kButtonsTall - kGap;
        const Rect all{kEdge, top, wide - 2 * kEdge, bottom - top};
        const float of_bosses = bosses(all);
        const Rect map{all.x, all.y + of_bosses, all.w, all.h - of_bosses};
        maps(map, live, seconds);
        row();
        list(map, seconds);
    }

    // ---- touches
    bool allowed(const Button& b) const {
        return b.what == Button::GameMenu || b.what == Button::Settings ? plan.touch != Touch::None : plan.touch == Touch::All;
    }
    const Button* at(float x, float y) const {
        for (auto i = buttons.rbegin(); i != buttons.rend(); ++i)
            if (in(i->second, x / unit, y / unit)) return allowed(i->first) ? &i->first : nullptr;
        return nullptr;
    }
    Order wish(int value) {
        if (s.moment != Moment::Play) return {};  // a scene: nothing happens, and nothing is heard
        open = None;
        return {Order::Switch, value | mods::kAloud};
    }
    Order press(const Button& b) {
        const bool plays = s.moment == Moment::Play;
        switch (b.what) {
            case Button::Room:
                if (large) large = false;
                else whole = !whole;
                return {Order::Nothing, 0, Order::Cursor};
            case Button::Chapter:
                large = !large;
                return {Order::Nothing, 0, Order::Cursor};
            case Button::Character: case Button::Pixl:
                if (b.value == (b.what == Button::Pixl ? s.pixl : kFirstCharacter + s.character)) return {plays ? Order::Refused : Order::Nothing};
                return wish(b.value);
            case Button::Filter:
                choices.hidden ^= 1u << b.value;
                return {Order::Filters, (int)choices.hidden, Order::Cursor};
            case Button::CardPage: return card_page++, Order{Order::Nothing, 0, Order::Cursor};
            case Button::Pixls: case Button::Items: case Button::Cards: case Button::Next: {
                const List which = b.what == Button::Pixls ? OfPixls : b.what == Button::Items ? OfItems : b.what == Button::Cards ? OfCards : OfNext;
                open = open == which ? None : which, armed = -1;
                return {Order::Nothing, 0, open ? Order::Decide : Order::Cancel};
            }
            case Button::Item: {
                const int i = b.value - 1;
                if (armed == i) return wish(s.items[i]);
                armed = i, armed_item = s.items[i], armed_for = 0;
                return {Order::Nothing, 0, Order::Cursor};
            }
            case Button::GameMenu:
                if (!plays && s.menu != kPlusMenu && s.menu != kMinusMenu) return {};
                open = None;
                return {Order::GameMenu};
            case Button::Settings:
                open = None;
                return {Order::OwnMenu};
            default:
                open = None;
                return {Order::Nothing, 0, Order::Cancel};
        }
    }
};

LevelPage::LevelPage(From from) : body_(std::make_unique<Body>(std::move(from))) {}
LevelPage::~LevelPage() = default;
void LevelPage::choose(const Choices& c) { body_->choices = c; }

const std::vector<Piece>& LevelPage::show(const Plan& plan, const State& s, const std::shared_ptr<const Live>& live, float w, float h, float seconds) {
    Body& b = *body_;
    b.work.take();
    if (plan.loads != b.plan.loads) b.names.clear();
    if (strcmp(plan.room, b.plan.room)) b.whole = false;
    if (strcmp(plan.room, b.plan.room) || plan.touch == Touch::None) b.open = Body::None, b.held.reset();
    b.plan = plan, b.s = s;
    b.unit = std::min(w / kWide, h / kTall), b.wide = w / b.unit, b.tall = h / b.unit;
    b.colour = kColours[std::clamp(plan.figures.chapter, 0, (int)std::size(kColours) - 1)];
    b.draw(live, seconds);
    return b.pieces;
}

Order LevelPage::touch(Finger what, float x, float y) {
    Body& b = *body_;
    if (what == Finger::Lost) return b.held.reset(), Order{};
    const Button* const under = b.at(x, y);
    if (what == Finger::Down) return b.held = under ? std::optional(*under) : std::nullopt, b.on_it = under, Order{};
    if (!b.held) return {};
    b.on_it = under && *under == *b.held;
    if (what == Finger::Moves) return {};
    const Button pressed = *b.held;
    b.held.reset();
    return b.on_it ? b.press(pressed) : Order{};
}

const std::string& LevelPage::text(int which) const {
    static const std::string kNone;
    const int i = which - body_->texts_from;
    return i >= 0 && i < (int)body_->texts.size() ? body_->texts[(size_t)i] : kNone;
}

void LevelPage::finish() { body_->room.finish(), body_->chapter.finish(), body_->work.finish(); }
std::string LevelPage::map() const { return body_->room.describe() + " | " + body_->chapter.describe(); }
std::string LevelPage::describe() const {
    std::string out;
    for (const auto& [b, r] : body_->buttons)
        if (body_->allowed(b)) out += (out.empty() ? "" : " ") + name(b) + (b.what == Button::Item && body_->armed == b.value - 1 ? "!" : "");
    for (const Piece& p : body_->pieces)
        if (p.kind == Piece::Text || p.kind == Piece::Paragraph) out += " \"" + text(p.which) + '"';
    return out;
}
bool LevelPage::find(const std::string& button, float& x, float& y) const {
    for (const auto& [b, r] : body_->buttons)
        if (name(b) == button) return x = (r.x + r.w / 2) * body_->unit, y = (r.y + r.h / 2) * body_->unit, true;
    return false;
}

}  // namespace hud
