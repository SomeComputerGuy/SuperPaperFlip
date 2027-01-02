#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dialog.h"
#include "sprites.h"

namespace ui {

struct Row {
    enum Kind { Heading, Title, Note, Toggle, Choice, Slider, Open, Delete, Slot };
    Kind kind = Note;
    std::string label, hint;
    std::vector<std::string> values;
    int at = 0;
    std::function<void(int)> act;
    bool wrap = true, enabled = true, indent = false;
    ImagePtr picture;
    bool first = true, second = true;  // of a slot: it has the first button, and the second one works
    int usual = -1;  // what `at` is when the player has not changed it
    std::function<void(Canvas&, Rect)> art = nullptr;  // of a note, above its words
    float art_height = 0;
    bool changed() const { return usual >= 0 && enabled && at != usual; }
};

using Rows = std::function<std::vector<Row>()>;

struct Tab {
    std::string name;
    Rows rows;
};

enum class Sound { Cursor, Decide, Cancel, Tab, Open, Close };
enum class Input { Left, Right, Up, Down, Ok, Back, PreviousTab, NextTab };

class SettingsView {
public:
    std::vector<Tab> tabs;
    std::string quit, back;
    std::function<void()> on_quit, on_close, on_info, on_music;  // on_music: missing without music
    std::function<void(Sound)> on_sound;
    float text_scale = 1;
    bool bare = false;  // only a dialog
    bool music_on = true;

    // behind everything; both may be missing
    void set_background(ImagePtr picture, std::unique_ptr<art::Scene> scene);
    void start(int tab);
    int tab() const { return tab_; }
    void refill();
    void open(Rows page);
    void back_to(size_t depth);
    size_t depth() const { return pages_.size(); }
    void ask(Dialog question, std::function<void(int)> answer);
    void say(Dialog message);  // in the place of the one that is asked
    bool asking() const { return asking_; }
    bool unseen() const { return asking_ && !dialog_.drawn(); }
    void dismiss() { asking_ = false, turn_++; }
    unsigned turn() const { return turn_; }  // another number after each change of the page or the dialog

    void input(Input key);
    void pointer(float x, float y, bool down, bool was_down);
    void wheel(float lines);
    void draw(Canvas& canvas, float seconds);

private:
    void settle();
    enum Zone { kTabs, kRows, kFoot };
    enum class Corner { None, Music, Info };
    struct Place {
        Rect all, button, second;
    };
    void play(Sound sound);
    void answer(int button);
    void quit_asked();
    void corner_asked(Corner corner);
    void step_tabs(int way);
    void handle(Input key);
    void choose_tab(int tab);
    void go_back();
    void leave_page();
    bool can(int row) const;
    void move(int way);
    void press(const Row& row, int sub, int way);
    void slide(int to);
    void slide_to(float x);
    float row_height(const Row& row, float width) const;
    float band_width(const Row& row) const;
    float value_need(const Row& row, const std::string& value) const;
    float top_of(int row) const;
    void draw_background(Canvas& c);
    void draw_cast(Canvas& c, Rect card);
    void draw_row(Canvas& c, const Row& row, const Place& at, bool focused) const;
    void draw_band(Canvas& c, const Row& row, Rect at) const;
    void draw_value(Canvas& c, Rect at, const std::string& text, bool left, bool right, bool focused, bool down, float dim = 1) const;
    void draw_slider(Canvas& c, Rect at, const std::string& text, int level, bool focused) const;
    void draw_tabs(Canvas& c, Rect page, float height, float start, float end);
    void draw_foot(Canvas& c, Rect page, float height);
    void draw_corners(Canvas& c, float height);
    float px(float v) const { return v * px_; }
    float sp(float v) const { return v * px_ * 0.909f * text_scale; }

    struct Page {
        Rows rows;
        int focus;
        float scroll;
    };
    struct Target {
        unsigned turn = 0;
        int row = -1, sub = 0, tab = -1, foot = -1;
        bool info = false, music = false, before = false;
        bool operator==(const Target&) const = default;
    };
    Target pressed_;
    unsigned turn_ = 0, slid_turn_ = 0;
    int tab_ = 0, row_ = -1, sub_ = 0, foot_ = 1, anchor_ = -1, slid_row_ = -1;
    Zone zone_ = kRows;
    std::vector<Page> pages_;
    std::vector<Row> rows_;
    std::vector<Place> places_;
    std::vector<Rect> tab_at_;
    std::vector<float> heights_;
    Rect foot_at_[2], view_, music_at_{}, info_at_{}, marked_{};
    float heights_for_ = 0, d_ = 1;  // d_: of dialogs and of our pictures
    float px_ = 1, anchor_top_ = 0, value_width_ = 0, scroll_ = 0, content_ = 0, cell_ = 0;
    float press_y_ = 0, press_scroll_ = 0, seconds_ = 0, slide_from_ = -10;
    int slide_way_ = 0;
    Corner corner_ = Corner::None;  // in the row of the tabs it is chosen, not a tab
    bool held_ = false, dragged_ = false, sliding_ = false, asking_ = false, reveal_ = false, played_ = false;
    ImagePtr background_;
    std::unique_ptr<art::Scene> scene_;
    Sprites sprites_;
    Dialog question_;
    DialogView dialog_;
    std::function<void(int)> answer_;
};

}  // namespace ui
