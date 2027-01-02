// SPDX-License-Identifier: MPL-2.0
#include "page.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <unordered_map>

#include "../system/item_names.h"
#include "../system/mods.h"
#include "chapter.h"
#include "level_map.h"
#include "map.h"
#include "work.h"

namespace hud {

namespace {

constexpr float kEdge = 24, kGap = 12, kRound = 16;
// A finger needs 7 mm. That is 115 of these units on the smallest display there is for the page (1240 x 1080 on 3.9 inches), so nothing to touch is smaller,
// and none of the app's own words is smaller than kWord (names from the disc may be, LevelPage.java); the arrangement that gives the largest unit is the one for a display.
constexpr float kHeadTall = 72, kCounterTall = 120, kLineTall = 64, kTouch = 120, kButtonsTall = 128;
constexpr struct Arrangement { float wide, tall; int keys, across, down, card_across, card_down; } kUsual{1240, 1080, 5, 4, 3, 3, 5}, kLow{2320, 640, 5, 6, 2, 6, 3}, kHigh{970, 1560, 3, 3, 4, 2, 7};
constexpr float kText = 52, kName = 46, kWord = 44;
constexpr float kGround = 0.1f, kPlate = 0.2f, kChosen = 0.5f;  // how bright: the panel wears where a still picture shines
constexpr uint32_t kInk = 0x2A1C10, kLight = 0xFFF6DC, kLetters = 0xE6E6E6, kFaint = 0x9A9A9A, kHp = 0xD84848, kScore = 0x4C8CE0;
// by chapter; the first one is for all that is in none
constexpr uint32_t kColours[] = {0x8C8C9C, 0x58B858, 0xB070D0, 0xE0A040, 0x5080E0, 0xC08050, 0xD05858, 0x60C0D0, 0x707080};
constexpr float kHeld = 0.92f, kOpens = 0.15f, kArmed = 4, kTold = 2, kVeil = 0.12f, kLongestVeil = 0.6f;  // seconds
constexpr float kLongScore = 466, kLineHp = 306, kLineCoins = 180, kLine = 48;
constexpr size_t kMostTexts = 1000;
constexpr float kTap = 20, kNotch = 1.2f, kFinger = 60, kLabelTall = 64;
constexpr float kWalks = 1100, kZooms = 3.5f, kPushed = 0.5f, kAgainAfter = 0.4f, kAgain = 0.12f, kFrame = 6;
constexpr uint32_t kFocus = 0xFFC83C;
constexpr int kSpokenRooms = 100000;

constexpr int kFirstPixl = 221, kPixls = 11, kFirstCharacter = 216;
constexpr int kDrinkIcon = 124, kMenuIcon = 13, kSettingsIcon = 14, kCardIcon = 134, kNextIcon = 94, kHpIcon = 132, kCoinIcon = 151;

uint32_t shade(uint32_t colour, float bright) { return mix(0, colour, bright); }
bool in(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }
Rect inset(const Rect& r, float by) { return {r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by}; }

struct Button {
    enum What : uint8_t { Filter, Cards, CardPage, Next, Room, Chapter, Character, Pixls, Items, GameMenu, Settings, Pixl, Item, Close, Guide, Leave, Back, kWhats } what = Close;
    int value = 0;
    bool operator==(const Button&) const = default;
};
constexpr const char* kButtons[Button::kWhats] = {"filter", "cards", "cards_page", "next", "room", "chapter", "character", "pixls", "items", "menu", "settings", "pixl", "item", "close", "guide", "leave", "back"};
std::string name(const Button& b) { return kButtons[b.what] + (b.value ? "." + std::to_string(b.value) : ""); }

}  // namespace

struct LevelPage::Body {
    From from;
    RoomMap room;
    LevelMap laid;
    Choices choices;
    uint32_t signs() const { return ~choices.hidden; }
    bool stage_things = false;                // the row of numbers has some to show
    int card_page = 0;
    std::map<int, std::string> fortunes;      // the fortune teller's texts, once they were read
    bool fortunes_asked = false;
    using Names = std::map<std::string, std::string, std::less<>>;
    std::optional<Names> room_names;          // from the disc, once they were read
    bool room_names_asked = false;
    bool whole = false;                       // the room's map shows all of it, not what is around the player
    bool there = true;                        // all maps are as they have to be
    struct Shown { bool large = false; int room = LevelMap::kHere; bool operator==(const Shown&) const = default; } now, was_shown;
    int picked = LevelMap::kHere;
    std::optional<LevelMap::Sign> sign;
    float sign_for = 0, tap_x = 0, tap_y = 0;
    int was_bosses = 0;                       // whose bars the maps, as they are drawn, leave room for
    float veil = 0, veiled = 0;               // over both maps while they change places

    // of now
    Plan plan;
    State s{}, was{};                         // was: when the player was last in a room
    const Arrangement* shape = &kUsual;
    float unit = 1, wide = kUsual.wide, tall = kUsual.tall;  // of the design; it grows with a display of another shape
    uint32_t colour = 0;
    std::vector<Piece> pieces;
    std::vector<std::pair<Button, Rect>> buttons;  // with what a finger may touch, which can be more than what is seen
    struct Read { Rect at; Word word; std::string text; };
    std::vector<Read> read;                   // what there is to read besides them

    std::optional<Button> held;
    bool on_it = false;                       // the finger is still where it was put down
    struct Grip {
        int fingers = 1;
        float x = 0, y = 0, apart = 0, far = 0;
        bool moves = false;
    };
    std::optional<Grip> grip;
    enum List : uint8_t { None, OfPixls, OfItems, OfCards, OfNext, OfSigns, OfHands } open = None, seen = None;
    float opened = 0;
    int armed = -1;                           // the place in the bag whose item is used with the next tap
    int16_t armed_item = 0;
    float armed_for = 0;
    int told = -1;                            // the kind of sign that was just switched, and for how long its name stands there
    float told_for = 0;
    bool handed = false;
    Marks marks;
    std::optional<Button> focus, focus_back;
    size_t list_from = 0;
    bool list_open = false;
    uint32_t keys_down = ~0u;
    float keys_for = 0;

    std::map<std::string, std::string, std::less<>> names;  // of the running game, by key; "#" and a number: of an item
    std::unordered_map<int, std::string> texts;  // by a number that no other text gets, of another page either: who draws them keeps them by it
    std::unordered_map<std::string, int> known_texts;
    std::unordered_map<int, ImagePtr> icons;
    Work work{"level page"};                  // the last one: its thread ends before anything else goes

    explicit Body(From f) : from(std::move(f)), room(from.signs, from.figure, [this](const std::string& key) { return words_of(key); }),
        laid(from.file, [this](art::Sign which) { return room.sign(which); }, [this](const std::string& figure) { return room.person(figure); }, [this](const std::string& key) { return words_of(key); }, [this](int item) { return item_icon(item); }) {}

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
    int text_id(std::string_view s) {
        static std::atomic<int> next{0};
        const auto [i, is_new] = known_texts.try_emplace(std::string(s));
        if (is_new) i->second = next++, texts.emplace(i->second, s);
        return i->second;
    }
    void text(std::string_view s, const Rect& r, float size, uint32_t rgb = kLetters, int align = 0, float alpha = 1, Piece::Kind kind = Piece::Text) {
        if (s.empty()) return;
        const int which = text_id(s);
        Piece& p = put(kind, r, alpha);
        p.which = which, p.colour = rgb, p.size = size * unit, p.align = align;
    }
    void word(Word w, const Rect& r, uint32_t rgb = kLetters, int align = 0, float alpha = 1, int lines = 1) {
        Piece& p = put(Piece::Words, r, alpha);
        p.which = (int)w, p.colour = rgb, p.size = kWord * unit, p.align = align, p.count = lines;
    }
    // What `draw` puts there is a button. While it is held it is a little smaller.
    void button(const Button& b, const Rect& r, auto&& draw) { button(b, r, r, draw); }
    void button(const Button& b, const Rect& r, const Rect& area, auto&& draw) {
        if (handed && focus == b) plate(inset(r, -kFrame), kFocus, 1, 1, kRound + kFrame);
        const size_t from_here = pieces.size();
        draw();
        buttons.push_back({b, area});
        if (!held || *held != b || !on_it) return;
        const float x = (r.x + r.w / 2) * unit, y = (r.y + r.h / 2) * unit;
        for (size_t i = from_here; i < pieces.size(); i++) {
            Piece& p = pieces[i];
            p.x = lerp(x, p.x, kHeld), p.y = lerp(y, p.y, kHeld), p.w *= kHeld, p.h *= kHeld, p.size *= kHeld;
        }
    }

    // ---- the page
    void head(Rect r) {
        const auto corner = [&](const Button& b, const std::string& sign, const std::string& mark) {
            const float w = mark.empty() ? kTouch : kTouch + 24 + (float)std::ranges::count_if(mark, [](char c) { return (c & 0xC0) != 0x80; }) * 26;
            r.w -= w + kGap;
            const Rect at{r.right() + kGap, r.y + (r.h - kHeadTall) / 2, w, kHeadTall};
            button(b, at, {at.x - kGap / 2, at.y - kEdge, at.w + kGap, kTouch}, [&] {
                plate(at, colour, b.what == Button::Guide && (open == OfSigns || open == OfHands) ? kChosen : 0.3f);
                text(sign, {at.right() - kTouch, at.y, kTouch, at.h}, kText, kLetters);
                if (!mark.empty()) print(mark, {at.x + 10, at.y + 10, w - kTouch, at.h - 20});
            });
        };
        if (handed) corner({Button::Leave}, "\u00D7", marks.back);
        corner({Button::Guide}, "?", handed ? marks.guide : "");
        const Figures& f = plan.figures;
        if (told >= 0) {
            picture(room.sign((art::Sign)told), {r.x, r.y, r.h, r.h});
            word(kind_word(told), {r.x + r.h + kGap, r.y, r.w - r.h - kGap, r.h}, kLetters, -1);
            pieces.back().align = -1, pieces.back().which |= (int)shown_word(told) << 8;
            return;
        }
        read.push_back({r, Word::None, (f.chapter ? part() + "  " : "") + place()});
        float x = r.x;
        if (f.chapter) {
            const Rect tag{x, r.y, 180, r.h};
            plate(tag, colour, kChosen);
            text(part(), tag, kText);
            x += tag.w + kGap;
        }
        text(place(), {x, r.y, r.right() - x, r.h}, kName, kLetters, -1);
    }
    void print(const std::string& mark, const Rect& r, float alpha = 1) {
        plate(r, kLight, 1, alpha, r.h / 2);
        text(mark, {r.x + 8, r.y, r.w - 16, r.h}, kWord, kInk, 0, alpha);
    }
    std::string part() const { return std::to_string(plan.figures.chapter) + '-' + std::to_string(plan.figures.part); }
    std::string place_name;  // key of the message
    std::string place() {
        const Figures& f = plan.figures;
        if (f.chapter) place_name = "place_stg" + std::to_string(f.chapter) + '_' + std::to_string(f.part);
        else if (!strncmp(plan.room, "dan_", 4)) place_name = "dungeon_001";
        else if (!strcmp(plan.room, s.room)) place_name = chapter_title(plan.room, s.place);  // else the player is on the way to another room, and the name stays
        const std::string& name = message(place_name);
        return floor() ? name + "  " + message("dungeon_002") + ' ' + std::to_string((floor() - 1) % 100 + 1) : name;
    }
    static Word kind_word(int sign) {
        switch ((art::Sign)sign) {
            case art::Sign::People: return Word::People;
            case art::Sign::Shop: return Word::Shops;
            case art::Sign::Things: return Word::Things;
            case art::Sign::Save: return Word::Save;
            default: return Word::Places;
        }
    }
    Word shown_word(int sign) const { return signs() >> sign & 1 ? Word::Shown : Word::Hidden; }
    int here() const { return chapter_room(plan.room, s.place); }  // where the player is for the chapter's map
    bool has_layout() const { return LevelMap::has(here()); }
    float counter_tall() const { return has_layout() && shape != &kLow ? kLineTall : kCounterTall; }
    size_t missing_cards() const { return chapter_cards(here(), s).size(); }
    // Who can be there, from the left, and from the right what the maps show, each kind to be switched off; one that nothing is left of has no button.
    void people_and_filters(Rect r, float second_row = 0) {
        const float step = std::min(r.w / (second_row ? 6 : 10), 150.0f);
        const auto at = [&](float x) { return Rect{x + 4, r.y + 4, step - 8, r.h - 8}; };
        constexpr art::Sign kHeads[] = {art::Sign::Mario, art::Sign::Peach, art::Sign::Bowser, art::Sign::Luigi};
        float x = r.x;
        for (int i = 0; i < 4; i++) {
            if (!(s.characters >> i & 1)) continue;
            const Rect plate_of = at(x);
            button({Button::Character, kFirstCharacter + i}, plate_of, {x, r.y, step, r.h}, [&] {
                plate(plate_of, colour, s.character == i ? kChosen : kPlate);
                picture(room.sign(kHeads[i]), inset(plate_of, 12));
            });
            x += step;
        }
        uint32_t kinds = (has_layout() ? laid.kinds() : room.kinds()) | (uint32_t)stage_things << (int)art::Sign::Things;
        Counts left{}, taken{};
        for (const int one : chapter_open(here(), s, choices.spoilers)) {
            const Counts there = chapter_counts(one, s, choices.spoilers), gone = chapter_taken(one, s, choices.spoilers);
            for (size_t i = 0; i < left.size(); i++) left[i] += there[i], taken[i] += gone[i];
        }
        for (size_t i = 0; i < left.size(); i++) kinds |= (uint32_t)(left[i] + taken[i] != 0) << i;
        const auto number = [&](const std::string& count, const Rect& on, bool bright) {
            text(count, {on.x + 4, on.bottom() - 50, on.w - 10, 48}, kWord, bright ? kLetters : kFaint, 1);
        };
        x = r.right(), r.y += second_row;
        if (const size_t missing = missing_cards()) {
            x -= step;
            const Rect plate_of = at(x);
            button({Button::Cards}, plate_of, {x, r.y, step, r.h}, [&] {
                plate(plate_of, colour, 0.12f);
                picture(icon(kCardIcon), {plate_of.x + 10, plate_of.y + 8, plate_of.w - 20, plate_of.h - 48}, 0.45f);
                const int all = chapter_card_count(here());
                number(std::to_string(all - (int)missing) + "/" + std::to_string(all), plate_of, true);
            });
        }
        for (const art::Sign one : {art::Sign::Things, art::Sign::Save, art::Sign::Shop, art::Sign::People, art::Sign::Places}) {
            const int i = (int)one;
            if (!(kinds >> i & 1)) continue;
            x -= step;
            const Rect plate_of = at(x);
            button({Button::Filter, i}, plate_of, {x, r.y, step, r.h}, [&] {
                const bool on = signs() >> i & 1;
                plate(plate_of, colour, on ? 0.35f : 0.12f);
                picture(room.sign(one), {plate_of.x + 10, plate_of.y + 8, plate_of.w - 20, plate_of.h - 48}, on ? 1 : 0.25f);
                if (const int all = left[(size_t)i] + taken[(size_t)i]) number(one == art::Sign::Things ? std::to_string(taken[(size_t)i]) + "/" + std::to_string(all) : std::to_string(all), plate_of, on);
            });
        }
    }
    void bar(const Rect& r, uint32_t rgb, float full) {
        const Rect all{r.x + 18, r.bottom() - 12, r.w - 36, 6};
        plate(all, colour, 0.35f, 1, 0), plate({all.x, all.y, all.w * std::clamp(full, 0.0f, 1.0f), all.h}, rgb, 0.8f, 1, 0);
    }
    void counter(const Rect& r, Word what, const std::string& number, uint32_t rgb, float full, int sign = -1) {
        read.push_back({r, what, number});
        plate(r, colour, kPlate);
        if (r.h < kCounterTall) {
            const float w = sign >= 0 ? r.h - 20 : r.w - kLongScore - 2 * 18, from = r.x + 18 + w + 8;
            if (sign >= 0) picture(icon(sign), {r.x + 14, r.y + 6, w, w});
            else word(what, {r.x + 18, r.y + 2, w, r.h - 8}, kFaint, -1);
            text(number, {from, r.y + 2, r.right() - 18 - from, r.h - 8}, kLine, kLetters, 1);
            if (rgb) bar({r.x, r.y, r.w, r.h + 5}, rgb, full);
            return;
        }
        word(what, {r.x + 18, r.y + 4, r.w - 36, 48}, kFaint, -1);
        text(number, {r.x + 18, r.y + 50, r.w - 36, 56}, kText, kLetters, 1);
        if (rgb) bar(r, rgb, full);
    }
    std::string hp() const { return std::to_string(plan.figures.hp) + " / " + std::to_string(plan.figures.most_hp); }
    std::string score() const { return std::to_string(plan.figures.score) + (plan.figures.next_score ? " / " + std::to_string(plan.figures.next_score) : ""); }
    void counters(const Rect& r) {
        const Figures& f = plan.figures;
        const float h = counter_tall();
        const bool two = shape == &kHigh;
        const float few = two ? (r.w - kGap) / 2 : (r.w - 2 * kGap) * 0.275f, hp_wide = two || h == kCounterTall ? few : kLineHp, coins_wide = two || h == kCounterTall ? few : kLineCoins;
        const Rect first{r.x, r.y, hp_wide, h}, last{r.right() - coins_wide, r.y, coins_wide, h};
        const Rect middle = two ? Rect{r.x, r.y + h + kGap, r.w, h} : Rect{first.right() + kGap, r.y, last.x - first.right() - 2 * kGap, h};
        counter(first, Word::Hp, hp(), kHp, (float)f.hp / (float)std::max(1, f.most_hp), kHpIcon);
        counter(middle, Word::Score, score(), kScore, f.next_score ? (float)f.score / (float)f.next_score : 1);
        counter(last, Word::Coins, std::to_string(f.coins), 0, 0, kCoinIcon);
    }
    // Takes its room from that of the maps
    int boss_count() const { return choices.boss_hp ? (int)std::ranges::count_if(s.bosses, [](const auto& b) { return b.card != 0; }) : 0; }
    bool bosses_below(const Rect& r) const { return shape == &kHigh && r.h > 1000; }  // one below the other
    Rect beside_bosses(Rect r, int count) const {  // what their bars leave of it
        if (!count) return r;
        if (shape == &kLow) return r.w -= 560 + kGap, r;
        const float took = (bosses_below(r) ? (float)count : 1) * (kCounterTall + kGap);
        return r.y += took, r.h -= took, r;
    }
    void bosses(const Rect& r) {
        const int count = boss_count();
        if (!count) return;
        const bool beside = shape == &kLow, below = bosses_below(r);
        const float w = beside ? 560 : below ? r.w : (r.w - (float)(count - 1) * kGap) / (float)count, h = beside ? std::min(kCounterTall, (r.h - 2 * kGap) / 3) : kCounterTall;
        if (was_bosses != count) {  // the maps still lie there
            const Rect left = beside_bosses(r, count);
            plate(beside ? Rect{left.right(), r.y, r.right() - left.right(), r.h} : Rect{r.x, r.y, r.w, left.y - r.y}, colour, kGround, 1, 0);
        }
        int i = -1;
        for (const auto& b : s.bosses) {
            if (!b.card) continue;
            i++;
            const Rect at{beside ? r.right() - w : r.x + (below ? 0 : (float)i * (w + kGap)), r.y + (beside || below ? (float)i * (h + kGap) : 0), w, h};
            read.push_back({at, Word::Hp, item_name(b.card) + "  " + std::to_string(b.hp) + " / " + std::to_string(b.most_hp)});
            plate(at, colour, kPlate);
            text(item_name(b.card), {at.x + 18, at.y + 4, w - 36, h * 0.42f}, kWord, kLetters, -1);
            text(std::to_string(b.hp) + " / " + std::to_string(b.most_hp), {at.x + 18, at.y + h * 0.44f, w - 36, h * 0.42f}, kWord, kLetters, 1);
            bar(at, kHp, (float)b.hp / (float)std::max<int>(1, b.most_hp));
        }
    }
    // ---- the maps
    Tones tones() const { return {mix(colour, 0, 0.2f), mix(colour, 0xFFFFFF, 0.5f), mix(colour, 0, 0.65f)}; }
    int floor() const { return !strncmp(plan.room, "dan_", 4) ? s.numbers[0] + 1 : 0; }  // of the two Pits: 1 to 200
    std::string town(bool other) {
        const std::string &one = message(other ? "place_town_ura_02" : "place_town_02"), &two = message(other ? "place_town_ura_03" : "place_town_03");
        size_t same = 0;
        while (same < std::min(one.size(), two.size()) && one[same] == two[same]) same++;
        while (same && (one[same] & 0xC0) == 0x80) same--;  // not in the middle of a letter
        return one.substr(0, std::min(same, one.find_first_of(" ,")));
    }
    // The name of a part of the town without that of the town, which stands over the map
    std::string words_of(const std::string& text) {
        if (text.starts_with("town")) return town(text == "town_ura");
        if (text.starts_with("room_")) return room_name(text);
        if (!text.starts_with("place_") && !text.starts_with("dungeon_") && !text.starts_with("in_")) return text;
        std::string name = message(text);
        const bool other = text.starts_with("place_town_ura_");
        if (chapter_page(chapter_room(plan.room)) != chapter_page(chapter_room(other ? "mac_12" : "mac_02"))) return name;  // of another town all of it
        const std::string town = this->town(other);
        const size_t at = town.empty() ? name.npos : name.find(town);
        if (at == name.npos) return name;
        size_t from = at;
        if (at > 2)  // "de", "di" before it
            if (const size_t gap = name.rfind(' ', at - 2); gap != name.npos && at - gap <= 4) from = gap;
        name.erase(from, at - from + town.size());
        constexpr const char* kBetween = " ,-:";
        name.erase(0, name.find_first_not_of(kBetween));
        name.erase(name.find_last_not_of(kBetween) + 1);
        return name;
    }
    // Paper with what is on it, and all of it is a button
    bool field(const Button& b, const Rect& r, const std::vector<Sprite>& all) {
        if (all.empty()) return false;
        buttons.push_back({b, r});
        Piece& clip = put(Piece::Field, r);
        clip.colour = kPaper, clip.size = kRound * unit;
        for (const Sprite& one : all) {
            if (!one.text.empty()) {
                const Rect at{r.x + one.x / unit, r.y + one.y / unit, one.w / unit, one.h / unit};
                if (one.disc) put(Piece::Plate, inset(at, -2), one.alpha).colour = kLight, pieces.back().size = (at.h / 2 + 2) * unit;
                Piece& p = put(Piece::Plate, at, (one.plate ? 1 : 0.9f) * one.alpha);
                p.colour = one.plate ? one.plate : one.own ? kInk : kLight, p.size = (one.disc ? at.h / 2 : 8) * unit;
                text(one.text, one.disc ? at : Rect{at.x + 4, at.y, at.w - 8, at.h}, at.h * (one.disc ? 0.86f : 0.92f), one.own || one.plate ? kLight : kInk, 0, one.alpha);
                continue;
            }
            if (!one.image) continue;
            Piece& p = pieces.emplace_back();
            p.kind = Piece::Picture, p.x = r.x * unit + one.x, p.y = r.y * unit + one.y, p.w = one.w, p.h = one.h, p.alpha = one.alpha, p.count = one.count, p.image = one.image, p.which = (int)one.image->id;
        }
        put(Piece::End, {});
        return true;
    }
    // Rooms that are all alike: rows of numbers. `now`: the place of the player's, or -1. Returns how high they are.
    float stages(const Rect& r, int count, int now, auto&& label, auto&& things) {
        constexpr float kBetween = 6, kLeast = 82, kCell = 92;
        const int across = std::min(count, (int)((r.w + kBetween) / (kLeast + kBetween))), rows = (count + across - 1) / across;
        const float w = (r.w - kBetween * (float)(across - 1)) / (float)across, all = (float)rows * (kCell + kBetween) - kBetween;
        for (int i = 0; i < count; i++) {
            const Rect at{r.x + (float)(i % across) * (w + kBetween), r.bottom() - all + (float)(i / across) * (kCell + kBetween), w, kCell};
            plate(at, colour, i == now ? kChosen + 0.15f : i < now ? 0.12f : 0.25f, 1, 8);
            text(std::to_string(label(i)), {at.x + 2, at.y + 2, w - 4, 48}, kWord, i < now ? kFaint : kLetters);
            const bool has = things(i);
            stage_things |= has;
            if (has && signs() >> (int)art::Sign::Things & 1) picture(room.sign(art::Sign::Things), {at.x + 2, at.y + 52, w - 4, 36});
        }
        return all;
    }
    float stages(const Rect& r) {
        stage_things = false;
        if (const int now = floor()) {  // the chest of each tenth floor
            const int from = now > 100 ? 100 : 0;
            return stages(r, 10, (now - from - 1) / 10, [](int i) { return 10 * (i + 1); }, [&](int i) { return i < 9 && !s.flag((uint32_t)(433 + i + (from ? 9 : 0))); });
        }
        return 0;
    }
    void maps(const Rect& all, const std::shared_ptr<const Live>& live, float seconds) {
        const auto as_drawn = [&] { return now == was_shown && boss_count() == was_bosses; };
        if (!as_drawn()) {
            if ((veil += seconds / kVeil) >= 1) was_shown = now, was_bosses = boss_count(), veil = 1, veiled = 0;
        } else if (veil > 0) {
            veiled += seconds;
        }
        const Rect r = beside_bosses(all, was_bosses);
        const float numbers = stages(r);
        Rect of_room = r, of_chapter = r;
        if (has_layout()) {
            if (was_shown.large) {
                of_room.w -= kTouch + kGap;
            } else {
                const float down = LevelMap::level_height(here(), r.w, r.h - kGap, 1);
                of_chapter.h = down, of_chapter.y = r.bottom() - down, of_room.h = r.h - down - kGap;
            }
        } else if (numbers) {
            of_room.h = r.h - numbers - kGap;
        }
        const auto size = [&](float v) { return std::round(v * unit); };
        if (has_layout()) {
            room.take();
            laid.look(plan.room, s, live, tones(), unit, choices.spoilers, signs());
            for (int* const one : {&now.room, &was_shown.room})
                if (*one != LevelMap::kHere && (!laid.known(*one) || *one == laid.here())) *one = LevelMap::kHere;
            if (!laid.known(picked) || picked == laid.here()) picked = LevelMap::kHere;
            const bool framed = handed && !focus && !open;
            if (framed) plate(inset(was_shown.large ? of_room : of_chapter, -kFrame), kFocus, 1, 1, kRound + kFrame);
            laid.frame(framed ? picked == LevelMap::kHere ? laid.here() : picked : -1);
            there = was_shown.large || field({Button::Chapter}, of_chapter, laid.level(size(of_chapter.w), size(of_chapter.h), seconds));
            there &= field({Button::Room}, of_room, laid.room(size(of_room.w), size(of_room.h), seconds, was_shown.room, was_shown.large));
            if (was_shown.large) label(of_room, seconds), back({r.right() - kTouch, r.y, kTouch, r.h});
        } else {
            const bool drawn = field({Button::Room}, of_room, room.show(plan.room, s, live, tones(), size(of_room.w), size(of_room.h), unit, seconds, whole, signs(), choices.spoilers));
            there = drawn || room.none();
        }
        if (as_drawn() && veil > 0 && (there || veiled > kLongestVeil)) veil = std::max(0.0f, veil - seconds / kVeil);
        if (veil > 0) plate({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, colour, kGround, veil, 0);
    }
    void label(const Rect& r, float seconds) {
        if (sign && ((sign_for += seconds) > kTold || now != was_shown || open)) sign.reset();
        if (!sign) return;
        const Rect at = laid.follow(*sign);
        const Rect seen{r.x + at.x / unit, r.y + at.y / unit, at.w / unit, at.h / unit}, in = inset(r, kGap);
        const float x = seen.x + seen.w / 2;
        if (x < in.x || x > in.right() || seen.bottom() < in.y || seen.y > in.bottom()) return sign.reset();
        const float above = seen.y - kGap - kLabelTall, y = above >= in.y ? above : std::min(seen.bottom() + kGap, in.bottom() - kLabelTall);
        Piece& p = put(sign->item ? Piece::NamedLabel : Piece::Label, {in.x, y, in.w, kLabelTall});
        p.which = sign->item ? text_id(item_name(sign->item)) : sign->says, p.colour = kLight, p.size = kWord * unit, p.count = (int)std::lround(x * unit);
    }
    void back(const Rect& r) {
        const float more = handed && !marks.map.empty() ? 72.0f : 0.0f;
        const Rect at{r.x, r.bottom() - kTouch - more, kTouch, kTouch + more};
        button({Button::Back}, at, [&] {
            plate(at, colour, 0.3f);
            text("\u2190", {at.x, at.bottom() - kTouch, kTouch, kTouch}, 84);
            if (more > 0) print(marks.map, {at.x + 14, at.y + 14, kTouch - 28, more - 14});
        });
    }
    Order show_room(int room, float x = 0, float y = 0, bool there = false) {
        laid.begin_at(there ? room : LevelMap::kHere, x, y);
        now = {true, room == laid.here() ? LevelMap::kHere : room}, sign.reset(), laid.unlight();
        return {Order::Nothing, 0, Order::Cursor};
    }
    Order show_level() {
        if (!now.large) return {};
        picked = now.room, now = {}, sign.reset(), laid.unlight();
        return {Order::Nothing, 0, Order::Cursor};
    }
    Order tap(bool on_level) {
        if (now != was_shown) return {};
        const Rect* const r = field_of(on_level ? Button::Chapter : Button::Room);
        if (!r) return {};
        const float x = tap_x - r->x * unit, y = tap_y - r->y * unit;
        if (on_level) {
            const int found = laid.room_at(x, y, kFinger * unit);
            if (found < 0) return {};
            return show_room(found, x, y, true);
        }
        if (!now.large) return show_room(LevelMap::kHere);
        const auto one = laid.sign_at(x, y, kFinger * unit);
        if (!one) return {};
        sign = one, sign_for = 0;
        return {Order::Nothing, 0, Order::Cursor};
    }
    bool pick(int step) {
        const auto all = laid.rooms();
        if (all.empty()) return false;
        const int is = picked == LevelMap::kHere ? laid.here() : picked, count = (int)all.size(), at = (int)(std::ranges::find(all, is, &LevelMap::Found::room) - all.begin());
        picked = all[(size_t)(at == count ? step > 0 ? 0 : count - 1 : (at + step + count) % count)].room;
        return true;
    }
    // One of the row below: a picture with a word
    void key(const Button& b, const Rect& r, bool chosen, Word what, auto&& draw) {
        button(b, inset(r, 4), r, [&] {
            plate(inset(r, 4), colour, chosen ? kChosen : kPlate);
            draw(Rect{r.x + 12, r.y + 12, r.w - 24, r.h - 68});
            word(what, {r.x + 4, r.bottom() - 54, r.w - 8, 46});
        });
    }
    void keys(const Rect& r) {
        const bool pixls = s.pixls >> 1, next_text = chapter_fortune(s) >= 0;
        const int count = 3 + pixls + next_text;
        int i = 0;
        const auto next = [&] {
            const int line = i / shape->keys, in_line = std::min(count - line * shape->keys, shape->keys), at = i++ % shape->keys;
            const float w = r.w / (float)in_line;
            return Rect{r.x + (float)at * w, r.bottom() - kButtonsTall * (float)((count - 1) / shape->keys + 1 - line), w, kButtonsTall};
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
        key({Button::Settings}, next(), false, Word::Settings, [&](const Rect& r) { picture(icon(kSettingsIcon), r); });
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
        std::erase_if(read, [&](const Read& b) { return in(r, b.at.x + b.at.w / 2, b.at.y + b.at.h / 2); });
        const size_t before = list_from = buttons.size();
        if (seen == OfNext) advice(r, a);
        else if (seen == OfSigns || seen == OfHands) guide(r, a);
        else if (seen == OfCards) cards(r, a);
        else choice(r, a);
        if (!open) buttons.resize(before);
    }
    void close(const Rect& at, float a) {
        button({Button::Close}, at, [&] {
            plate(at, colour, 0.3f, a);
            word(Word::Close, inset(at, 8), kLetters, 0, a);
        });
    }
    void guide(const Rect& r, float a) {
        buttons.push_back({{Button::Close}, r});
        struct Line { Word word; std::function<void(const Rect&)> draw; };
        const auto disc = [&](const Rect& r, const std::string& letter, uint32_t rgb) {
            const Rect at{r.x + (r.w - r.h) / 2 + 6, r.y + 6, r.h - 12, r.h - 12};
            plate(at, rgb, 1, a, at.h / 2), text(letter, at, at.h * 0.8f, kLight, 0, a);
        };
        std::vector<Line> lines;
        if (seen == OfSigns)
            lines = {{Word::KeyHere, [&](const Rect& r) { picture(room.sign((art::Sign)((int)art::Sign::Mario + std::min<int>(s.character, 3))), r, a); }},
                     {Word::KeyLetter, [&](const Rect& r) { disc(r, "A", LevelMap::kLetterPlate); }},
                     {Word::KeyStory, [&](const Rect& r) { disc(r, "A", LevelMap::kWayPlate); }},
                     {Word::KeyPale, [&](const Rect& r) { plate(inset(r, 2), kPaper, 1, a), picture(laid.door(false, false), inset(r, 4), 0.45f * a); }},
                     {Word::KeyLands, [&](const Rect& r) { plate(inset(r, 2), kPaper, 1, a), picture(laid.door(false, true), inset(r, 8), a); }},
                     {Word::KeyHalf, [&](const Rect& r) { plate(inset(r, 2), kInk, 1, a), text("\u00BD", inset(r, 4), kText, kLight, 0, a); }},
                     {Word::KeyThings, [&](const Rect& r) { picture(room.sign(art::Sign::Things), r, a); }},
                     {Word::KeyPlaces, [&](const Rect& r) { picture(room.sign(art::Sign::Hint), r, a); }},
                     {Word::KeyCards, [&](const Rect& r) { picture(icon(kCardIcon), r, a); }},
                     {Word::KeyCounts, [&](const Rect& r) { text("2/5", r, kText, kLetters, 0, a); }}};
        else
            for (const auto& [word, mark] : {std::pair{Word::HandMove, &marks.move}, {Word::HandZoom, &marks.zoom}, {Word::HandMap, &marks.map}, {Word::HandMario, &marks.mario}, {Word::HandLetter, &marks.letter},
                                             {Word::HandRow, &marks.row}, {Word::HandBack, &marks.back}, {Word::HandGuide, &marks.guide}})
                if (!mark->empty()) lines.push_back({word, [&, mark](const Rect& r) { print(*mark, inset(r, 4), a); }});
        const int columns = shape == &kLow ? 2 : 1, rows = ((int)lines.size() + columns - 1) / columns;
        const float sign = seen == OfSigns ? 110 : 280, w = (r.w - (float)(columns + 1) * kGap) / (float)columns, h = std::min((r.h - 2 * kGap) / (float)rows, 110.0f);
        for (int i = 0; i < (int)lines.size(); i++) {
            const Rect at{r.x + kGap + (float)(i / rows) * (w + kGap), r.y + kGap + (float)(i % rows) * h, w, h};
            const float high = std::min(h - 6, 84.0f);
            lines[(size_t)i].draw({at.x, at.y + (h - high) / 2, sign, high});
            const Rect says{at.x + sign + 2 * kGap, at.y, w - sign - 2 * kGap, h};
            word(lines[(size_t)i].word, says, kLetters, -1, a, h >= 2 * kLine ? 2 : 1);
            if (open) read.push_back({at, lines[(size_t)i].word, {}});
        }
    }
    void choice(const Rect& r, float a) {
        const int kAcross = shape->across, kDown = shape->down;
        const float w = (r.w - (float)(kAcross + 1) * kGap) / (float)kAcross, h = (r.h - (float)(kDown + 1) * kGap) / (float)kDown;
        for (int i = 0; i < kAcross * kDown; i++) {
            const Rect at{r.x + kGap + (float)(i % kAcross) * (w + kGap), r.y + kGap + (float)(i / kAcross) * (h + kGap), w, h};
            const Rect of{at.x + 12, at.y + 8, w - 24, h - 122}, below{at.x + 8, at.bottom() - 110, w - 16, 106};
            if (i == kAcross * kDown - 1) {
                close(at, a);
            } else if (seen == OfPixls) {
                if (i >= kPixls || !(s.pixls >> (i + 1) & 1)) continue;
                button({Button::Pixl, kFirstPixl + i}, at, [&] {
                    plate(at, colour, s.pixl == kFirstPixl + i ? kChosen : 0.25f, a);
                    picture(item_icon(kFirstPixl + i), of, a);
                    text(item_name(kFirstPixl + i), below, kWord, kLetters, 0, a, Piece::Paragraph);
                });
            } else if (i < (int)std::size(s.items) && s.items[i] > 0) {
                button({Button::Item, i + 1}, at, [&] {
                    const bool again = armed == i;
                    plate(at, colour, again ? 0.6f : 0.25f, a);
                    picture(item_icon(s.items[i]), of, a);
                    if (again) word(Word::TapAgain, below, 0xFFFFFF, 0, a, 2);
                    else text(item_name(s.items[i]), below, kWord, kLetters, 0, a, Piece::Paragraph);
                });
            }
        }
    }
    // The Catch Cards that this part of the story still has
    void cards(const Rect& r, float a) {
        const int kAcross = shape->card_across, kDown = shape->card_down, kEach = kAcross * kDown - 2;
        const std::vector<int> all = chapter_cards(here(), s);
        const int count = ((int)all.size() + kEach - 1) / kEach;
        card_page = count ? card_page % count : 0;
        const float w = (r.w - (float)(kAcross + 1) * kGap) / (float)kAcross, h = (r.h - (float)(kDown + 1) * kGap) / (float)kDown;
        const auto cell = [&](int i) { return Rect{r.x + kGap + (float)(i % kAcross) * (w + kGap), r.y + kGap + (float)(i / kAcross) * (h + kGap), w, h}; };
        for (int i = 0; i < kEach && card_page * kEach + i < (int)all.size(); i++) {
            const Rect at = cell(i);
            const int item = all[(size_t)(card_page * kEach + i)];
            if (open) read.push_back({at, Word::None, item_name(item)});
            plate(at, colour, 0.22f, a);
            picture(item_icon(item), {at.x + 6, at.y + 14, 80, h - 28}, a);
            text(item_name(item), {at.x + 92, at.y + 4, w - 96, h - 8}, kWord, kLetters, -1, a, Piece::Paragraph);
        }
        if (count > 1) {
            const Rect at = cell(kEach);
            button({Button::CardPage}, at, [&] {
                plate(at, colour, 0.3f, a);
                text(std::to_string(card_page + 1) + " / " + std::to_string(count) + "  >", inset(at, 10), kWord, kLetters, 0, a);
            });
        }
        close(cell(kEach + 1), a);
    }
    // What the fortune teller in Flipside would say now, from the disc, in the game's language
    void advice(const Rect& r, float a) {
        if (!fortunes_asked && !message(kNameOfAPlace).empty()) {
            fortunes_asked = true;
            work.run([this, name = message(kNameOfAPlace)]() -> std::function<void()> {
                auto read = std::make_shared<std::map<int, std::string>>(read_fortunes(name));
                return [this, read] { fortunes = std::move(*read); };
            });
        }
        if (const auto i = fortunes.find(chapter_fortune(s)); i != fortunes.end()) {
            if (open) read.push_back({{r.x + 60, r.y + 40, r.w - 120, r.h - 200}, Word::None, i->second});
            text(i->second, {r.x + 60, r.y + 40, r.w - 120, r.h - 200}, 50, kLetters, 0, a, Piece::Paragraph);
        }
        close({r.x + r.w / 2 - 180, r.bottom() - 136, 360, 120}, a);
    }
    // Each language has a folder; the one that the game reads has this text for the place.
    static constexpr const char* kNameOfAPlace = "place_town_02";
    struct Folder { const char* name; ChapterRoomName::Language language; };
    void texts_of(const Folder& folder, const std::string& name, auto&& take) const {
        const bool japanese = folder.language == ChapterRoomName::Japanese;
        std::vector<uint8_t> file;
        if (!from.file(std::string("msg/") + folder.name + '/' + name, file)) return;
        const std::string_view all((const char*)file.data(), file.size());
        for (size_t at = 0; at < all.size();) {
            const size_t end = all.find('\0', at), last = end == all.npos ? end : all.find('\0', end + 1);
            if (last == all.npos) return;
            const std::string_view text = all.substr(end + 1, last - end - 1);
            take(all.substr(at, end - at), [&] { return japanese ? item_names::from_japanese(item_names::plain(text, true)) : item_names::plain(text); });
            at = last + 1;
        }
    }
    std::optional<Folder> folder_of(const std::string& place) const {
        using enum ChapterRoomName::Language;
        for (const Folder& folder : {Folder{"JP", Japanese}, {"KR", Korean}, {"UK", English}, {"US", English}, {"GE", German}, {"FR", French}, {"SP", Spanish}, {"IT", Italian}}) {
            bool is_it = false;
            texts_of(folder, "global.txt", [&](std::string_view key, auto&& text) {
                if (key == kNameOfAPlace) is_it = text() == place;
            });
            if (is_it) return folder;
        }
        return {};
    }
    std::map<int, std::string> read_fortunes(const std::string& place) const {
        std::map<int, std::string> out;
        const auto folder = folder_of(place);
        if (!folder) return out;
        constexpr std::string_view kKey = "fortune_teller_";
        texts_of(*folder, "machi.txt", [&](std::string_view key, auto&& text) {
            if (!key.starts_with(kKey)) return;
            std::string line;
            for (const char c : text())
                if (c != '\n') line += c;
                else if (!line.empty() && line.back() != ' ' && folder->language != ChapterRoomName::Japanese) line += ' ';
            out[atoi(std::string(key.substr(kKey.size())).c_str())] = line;
        });
        return out;
    }
    // The names of rooms that stand in the texts of the chapters, of which the game has only one in memory
    Names read_room_names(const std::string& place) const {
        Names out;
        const auto folder = folder_of(place);
        if (!folder) return out;
        for (const char* file : {"global.txt", "machi.txt", "stg1.txt", "stg2.txt", "stg3.txt", "stg4.txt", "stg5.txt", "stg6.txt", "stg7.txt", "stg8.txt"})
            texts_of(*folder, file, [&](std::string_view key, auto&& text) {
                chapter_names(folder->language, key, text, out);
            });
        return out;
    }
    std::string room_name(const std::string& room) {
        if (!room_names_asked && !message(kNameOfAPlace).empty()) {
            room_names_asked = true;
            work.run([this, name = message(kNameOfAPlace)]() -> std::function<void()> {
                auto read = std::make_shared<Names>(read_room_names(name));
                return [this, read] { room_names = std::move(*read); };
            });
        }
        if (!room_names) return {};
        const auto i = room_names->find(room);
        return i == room_names->end() ? kNameless : i->second;
    }

    void draw(const std::shared_ptr<const Live>& live, float seconds) {
        pieces.clear(), buttons.clear(), read.clear();
        if (texts.size() > kMostTexts) texts.clear(), known_texts.clear();
        plate({0, 0, wide, tall}, colour, kGround, 1, 0);
        if (told >= 0 && (told_for += seconds) > kTold) told = -1;
        const Rect all = inset({0, 0, wide, tall}, kEdge);
        const bool low = shape == &kLow, high = shape == &kHigh;
        const float below = high ? 2 * kTouch + 2 * kButtonsTall : low ? kButtonsTall : kTouch + kButtonsTall, top = low ? kCounterTall : kHeadTall + kGap + (high ? 2 * counter_tall() + kGap : counter_tall());
        head({all.x, all.y, low ? 1000 : all.w, low ? kCounterTall : kHeadTall});
        counters(low ? Rect{all.x + 1000 + kGap, all.y, all.w - 1000 - kGap, top} : Rect{all.x, all.y + kHeadTall + kGap, all.w, top - kHeadTall - kGap});
        Rect map{all.x, all.y + top + kGap, all.w, all.h - top - below - 2 * kGap};
        // the lists take the room of what isn't needed meanwhile
        const Rect over{map.x, low ? all.y : map.y, map.w, low ? map.bottom() - all.y : all.bottom() - (high ? 2 * kButtonsTall : kButtonsTall) - map.y};
        maps(map, live, seconds);
        bosses(map);
        const float row = all.bottom() - below;
        if (low) {
            const float side = std::clamp(all.w * 0.48f, 1106.0f, 1500.0f);
            people_and_filters({all.x, row + (kButtonsTall - kTouch) / 2, side, kTouch}), keys({all.x + side + kGap, row, all.w - side - kGap, kButtonsTall});
        } else {
            people_and_filters({all.x, row, all.w, kTouch}, high ? kTouch : 0), keys({all.x, row + (high ? 2 : 1) * kTouch, all.w, below - (high ? 2 : 1) * kTouch});
        }
        list(over, seconds);
        settle_focus();
    }

    std::vector<std::pair<Button, Rect>> reachable() const {
        std::vector<std::pair<Button, Rect>> all;
        for (size_t i = open && opened > 0 ? list_from : 0; i < buttons.size(); i++) {
            const Button& b = buttons[i].first;
            if (b.what != Button::Room && b.what != Button::Chapter && b.what != Button::Back && b.what != Button::Guide && b.what != Button::Leave && allowed(b)) all.push_back(buttons[i]);
        }
        return all;
    }
    void settle_focus() {
        if (!handed) return;
        if ((open != None) != list_open) {
            list_open = open != None;
            if (list_open) focus_back = std::exchange(focus, std::nullopt);
            else focus = std::exchange(focus_back, std::nullopt);
        }
        const auto all = reachable();
        if (focus && std::ranges::find(all, *focus, &std::pair<Button, Rect>::first) == all.end()) focus.reset();
        if (!focus && list_open && opened > 0 && !all.empty()) focus = all.front().first;
    }
    void name_focus() {
        if (focus && focus->what == Button::Filter) told = focus->value, told_for = 0;
        else told = -1;
    }
    void go(float x, float y) {
        const auto all = reachable();
        if (all.empty()) return;
        const auto from = focus ? std::ranges::find(all, *focus, &std::pair<Button, Rect>::first) : all.end();
        if (from == all.end()) {
            const auto first = std::ranges::find(all, Button::Filter, [](const auto& b) { return b.first.what; });
            focus = first == all.end() || y < 0 ? all.back().first : first->first;
            return name_focus();
        }
        const Rect& was = from->second;
        const std::pair<Button, Rect>* best = nullptr;
        float least = 1e9f;
        for (const auto& one : all) {
            const float dx = one.second.x + one.second.w / 2 - was.x - was.w / 2, dy = one.second.y + one.second.h / 2 - was.y - was.h / 2, along = dx * x + dy * y, across = std::fabs(dx * y) + std::fabs(dy * x);
            if (along < 8 || (x != 0 && across > was.h / 2)) continue;
            if (const float cost = along + 2 * across; cost < least) least = cost, best = &one;
        }
        if (best) focus = best->first;
        else if (y < 0 && !open) focus.reset();
        name_focus();
    }
    Order act(uint32_t key) {
        const Order moved{Order::Nothing, 0, Order::Cursor};
        switch (key) {
            case Hands::Back:
                if (open) return open = None, Order{Order::Nothing, 0, Order::Cancel};
                if (focus) return focus.reset(), told = -1, Order{Order::Nothing, 0, Order::Cancel};
                return {Order::Leave};
            case Hands::Guide:
                open = open == OfSigns && handed ? OfHands : open == OfSigns || open == OfHands ? None : OfSigns;
                return {Order::Nothing, 0, open ? Order::Decide : Order::Cancel};
            case Hands::Accept:
                if (focus) return press(*focus);
                if (open) return {};
                if (has_layout()) return now.large ? show_level() : show_room(picked == LevelMap::kHere ? laid.here() : picked);
                whole = !whole;
                return moved;
            case Hands::Mario:
                if (open) return {};
                focus.reset(), laid.unlight(), whole = false, picked = LevelMap::kHere;
                if (zooms() && now.room == LevelMap::kHere) laid.mario();
                now.room = LevelMap::kHere, sign.reset();
                return moved;
            case Hands::Left: case Hands::Right: {
                const int step = key == Hands::Left ? -1 : 1;
                if (focus || open) return go((float)step, 0), moved;
                return has_layout() && now == was_shown && (now.large ? laid.letter(step) : pick(step)) ? moved : Order{};
            }
            default: return go(0, key == Hands::Up ? -1.0f : 1.0f), moved;
        }
    }

    // ---- touches
    bool allowed(const Button& b) const {
        if (b.what == Button::Leave) return true;
        if (b.what == Button::Settings) return plan.touch != Touch::None;
        return plan.touch == Touch::All || (b.what == Button::GameMenu && plan.touch == Touch::Menus);
    }
    const Button* at(float x, float y) const {
        for (auto i = buttons.rbegin(); i != buttons.rend(); ++i)
            if (in(i->second, x / unit, y / unit)) return allowed(i->first) ? &i->first : nullptr;
        return nullptr;
    }
    const Rect* field_of(Button::What map) const {
        const Button b{map};
        const auto i = std::ranges::find(buttons, b, &std::pair<Button, Rect>::first);
        return i == buttons.end() ? nullptr : &i->second;
    }
    bool on_map(const Button* b) const { return b && has_layout() && (b->what == Button::Room || b->what == Button::Chapter); }
    bool zooms() const { return has_layout() && now.large && now == was_shown; }
    void zoom(float factor, float x, float y) {
        if (const Rect* const r = zooms() ? field_of(Button::Room) : nullptr) laid.zoom(factor, x - r->x * unit, y - r->y * unit);
    }
    void drag(float x, float y, int fingers, float apart) {
        Grip& g = *grip;
        if (fingers != g.fingers) {
            g.moves = true;
        } else {
            g.far += std::hypot(x - g.x, y - g.y);
            if (!g.moves && g.far < kTap * unit) {
                g.x = x, g.y = y;
                return;
            }
            g.moves = true;
            if (fingers > 1 && g.apart > 0 && apart > 0) zoom(apart / g.apart, x, y);
            if (zooms() && (fingers > 1 || laid.movable())) laid.move(x - g.x, y - g.y);
        }
        g.fingers = fingers, g.x = x, g.y = y, g.apart = apart;
    }
    Order wish(int value) {
        if (s.moment != Moment::Play) return {};  // a scene: nothing happens, and nothing is heard
        open = None;
        return {Order::Switch, value | mods::kAloud};
    }
    Order press(Button b) {
        const bool plays = s.moment == Moment::Play;
        switch (b.what) {
            case Button::Room:
                if (has_layout()) return tap(false);
                whole = !whole;
                return {Order::Nothing, 0, Order::Cursor};
            case Button::Chapter: return tap(true);
            case Button::Back: return show_level();
            case Button::Character: case Button::Pixl:
                if (b.value == (b.what == Button::Pixl ? s.pixl : kFirstCharacter + s.character)) return {plays ? Order::Refused : Order::Nothing};
                return wish(b.value);
            case Button::Filter:
                choices.hidden ^= 1u << b.value, told = b.value, told_for = 0;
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
            case Button::Guide: return act(Hands::Guide);
            case Button::Leave: return {Order::Leave};
            default:
                open = None;
                return {Order::Nothing, 0, Order::Cancel};
        }
    }
};

LevelPage::LevelPage(From from) : body_(std::make_unique<Body>(std::move(from))) {}
LevelPage::~LevelPage() = default;
bool LevelPage::there() const { return body_->there; }
void LevelPage::choose(const Choices& c) { body_->choices = c; }

const std::vector<Piece>& LevelPage::show(const Plan& plan, const State& s, const std::shared_ptr<const Live>& live, float w, float h, float seconds) {
    Body& b = *body_;
    b.work.take();
    if (plan.loads != b.plan.loads) b.names.clear();
    if (strcmp(plan.room, b.plan.room)) b.whole = false, b.sign.reset();
    if (strcmp(plan.room, b.plan.room) || (plan.touch != b.plan.touch && plan.touch != Touch::All)) b.open = Body::None, b.held.reset(), b.grip.reset(), b.told = -1;
    const State& before = b.s;
    const bool other = s.loads != before.loads || s.files != before.files || s.sequence == kTitle || s.sequence == kFiles;
    if (other) b.was = {}, b.now = b.was_shown = {}, b.veil = b.veiled = 0, b.picked = LevelMap::kHere, b.sign.reset();
    const uint64_t found = s.found | (other ? 0 : before.found | chapter_found(b.was, s));
    b.plan = plan, b.s = s, b.s.found = found;
    if (s.in_room()) b.was = s;
    if (w < 1 || h < 1) return b.pieces.clear(), b.buttons.clear(), b.read.clear(), b.held.reset(), b.grip.reset(), b.pieces;
    const auto unit = [&](const Arrangement& a) { return std::min(w / a.wide, h / a.tall); };
    b.shape = &kUsual;
    for (const Arrangement* a : {&kLow, &kHigh}) if (unit(*a) > unit(*b.shape)) b.shape = a;
    b.unit = unit(*b.shape), b.wide = w / b.unit, b.tall = h / b.unit;
    b.colour = kColours[std::clamp(plan.figures.chapter, 0, (int)std::size(kColours) - 1)];
    b.draw(live, seconds);
    return b.pieces;
}

Order LevelPage::touch(Finger what, float x, float y, int fingers, float apart) {
    Body& b = *body_;
    if (what == Finger::Lost) return b.held.reset(), b.grip.reset(), Order{};
    const Button* const under = b.at(x, y);
    b.tap_x = x, b.tap_y = y;
    if (what == Finger::Down) {
        b.held = under ? std::optional(*under) : std::nullopt, b.on_it = under, b.grip.reset();
        if (b.on_map(under)) b.grip = {1, x, y};
        return {};
    }
    if (!b.held) return {};
    if (b.grip) {
        if (what == Finger::Moves) return b.drag(x, y, fingers, apart), Order{};
        const Button pressed = *b.held;
        const bool tap = !b.grip->moves;
        b.held.reset(), b.grip.reset();
        return tap ? b.press(pressed) : Order{};
    }
    if (fingers > 1) return {};
    b.on_it = under && *under == *b.held;
    if (what == Finger::Moves) return {};
    const Button pressed = *b.held;
    b.held.reset();
    return b.on_it ? b.press(pressed) : Order{};
}

void LevelPage::wheel(float steps, float x, float y) {
    if (body_->on_map(body_->at(x, y))) body_->zoom(std::pow(kNotch, steps), x, y);
}

bool LevelPage::handed() const { return body_->handed; }
void LevelPage::hand(bool on, const Marks& marks) {
    Body& b = *body_;
    b.marks = marks;
    if (b.handed == on) return;
    b.held.reset(), b.grip.reset();
    b.handed = on, b.open = Body::None, b.focus.reset(), b.focus_back.reset(), b.list_open = false, b.keys_down = ~0u, b.keys_for = 0, b.told = -1, b.laid.unlight(), b.picked = LevelMap::kHere;
    if (!on) b.now.room = LevelMap::kHere;
}
Order LevelPage::steer(const Hands& hands, float seconds) {
    Body& b = *body_;
    if (!b.handed) return {};
    constexpr uint32_t kWays = Hands::Up | Hands::Down | Hands::Left | Hands::Right;
    uint32_t keys = hands.keys;
    if (b.open) keys |= (hands.x < -kPushed ? Hands::Left : hands.x > kPushed ? Hands::Right : 0) | (hands.y < -kPushed ? Hands::Up : hands.y > kPushed ? Hands::Down : 0);
    uint32_t fresh = keys & ~b.keys_down;
    b.keys_for = keys & kWays && !(fresh & kWays) ? b.keys_for + seconds : 0;
    if (b.keys_down != ~0u && b.keys_for > kAgainAfter) b.keys_for = kAgainAfter - kAgain, fresh |= keys & kWays;
    b.keys_down = keys;
    if (b.plan.touch == Touch::None) return fresh & Hands::Back ? Order{Order::Leave} : Order{};
    if (!b.open && b.zooms()) {
        if (hands.zoom != 0) b.laid.zoom(std::pow(kZooms, hands.zoom * seconds));
        if ((hands.x != 0 || hands.y != 0) && b.laid.movable()) b.laid.move(-hands.x * kWalks * b.unit * seconds, -hands.y * kWalks * b.unit * seconds);
    }
    Order order;
    for (uint32_t key = Hands::Accept; key <= Hands::Right; key <<= 1)
        if (fresh & key && order.what == Order::Nothing)
            if (const Order one = b.act(key); one.what != Order::Nothing || one.sound != Order::Silent) order = one;
    return order;
}

const std::string& LevelPage::text(int which) const {
    static const std::string kNone;
    const auto i = body_->texts.find(which);
    return i != body_->texts.end() ? i->second : kNone;
}

void LevelPage::finish() { body_->room.finish(), body_->laid.finish(), body_->work.finish(); }
std::vector<Spoken> LevelPage::spoken() {
    Body& b = *body_;
    std::vector<Spoken> all;
    const auto say = [&](int id, const Rect& r, Word word, const std::string& text = {}, int state = -1, bool taps = false) {
        all.push_back({id, r.x * b.unit, r.y * b.unit, r.w * b.unit, r.h * b.unit, word, text.empty() ? -1 : b.text_id(text), state, taps});
    };
    if (b.plan.touch == Touch::None) return all;
    for (size_t i = 0; i < b.read.size(); i++) say((int)i, b.read[i].at, b.read[i].word, b.read[i].text);
    for (size_t i = 0; i < b.buttons.size(); i++) {
        const auto& [button, r] = b.buttons[i];
        if (!b.allowed(button)) continue;
        Word word = Word::None;
        std::string text;
        int state = -1;
        switch (button.what) {
            case Button::Filter: word = Body::kind_word(button.value), state = b.signs() >> button.value & 1; break;
            case Button::Cards: word = Word::Cards, text = std::to_string(b.missing_cards()); break;
            case Button::CardPage: word = Word::Cards, text = std::to_string(b.card_page + 1); break;
            case Button::Next: word = Word::WhatNext; break;
            case Button::Room: word = Word::RoomMap; break;
            case Button::Chapter: case Button::Back: word = Word::LevelMap; break;
            case Button::Character: text = b.item_name(button.value), state = b.s.character == button.value - kFirstCharacter; break;
            case Button::Pixls: word = Word::Pixls, text = b.s.pixl >= kFirstPixl ? b.item_name(b.s.pixl) : ""; break;
            case Button::Items: word = Word::Items; break;
            case Button::GameMenu: word = Word::GameMenu; break;
            case Button::Settings: word = Word::Settings; break;
            case Button::Guide: word = Word::Guide; break;
            case Button::Pixl: text = b.item_name(button.value), state = b.s.pixl == button.value; break;
            case Button::Item: text = b.item_name(b.s.items[button.value - 1]), word = b.armed == button.value - 1 ? Word::TapAgain : Word::None; break;
            default: word = Word::Close;
        }
        say(1000 * (button.what + 1) + button.value, r, word, text, state, true);
    }
    if (const Rect* const r = b.has_layout() && b.plan.touch == Touch::All && !b.open ? b.field_of(Button::Chapter) : nullptr)
        for (const LevelMap::Found& one : b.laid.rooms())
            say(kSpokenRooms + one.room, {r->x + one.at.x / b.unit, r->y + one.at.y / b.unit, one.at.w / b.unit, one.at.h / b.unit}, Word::RoomMap, one.name, -1, true);
    return all;
}
std::string LevelPage::map() const { return body_->has_layout() ? body_->laid.describe() : body_->room.describe(); }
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
