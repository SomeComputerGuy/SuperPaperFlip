// SPDX-License-Identifier: MPL-2.0
// The pages before the game as a picture that moves: the game's title sky and hills, its logo, its whole cast walking by
// below, the Pure Hearts that rise beside the logo, others who look in from the sides, and Count Bleck who flies across and leaves little hearts behind. Only where everything is; computers and Android draw it each their way.
#pragma once
#include <deque>
#include <memory>
#include <random>
#include <utility>
#include <vector>

#include "look.h"

namespace art {

struct Sprite {
    const Picture* picture;          // until the next draw()
    float x = 0, y = 0, w = 0, h = 0;  // x, y: its middle
    float degrees = 0, alpha = 1;
    // In place of all these: triangles with parts of the picture, so many of the corners of the same draw(). `adds`: their light is added.
    int from = 0, count = 0;
    bool adds = false;
};

class Scene {
public:
    explicit Scene(std::shared_ptr<Studio> studio) : studio_(std::move(studio)) {}
    bool ready();  // its backdrop is there
    // `side`: its shorter side, or what stands for it; `taken`: the buttons in the corners and what else covers the page; the card is
    // in the middle, below the logo
    void place(float w, float h, float side, const std::vector<Place>& taken, float card_wide, float card_tall);
    // Instead of place(), for the second screen of a device, which has no card: a row above and one below, the logo between them
    // with the Pixls and the Pure Hearts all around it. Both screens may take their figures from the same studio.
    // `calm`, beside the running game: no rows, and what is there barely moves; Count Bleck flies over every part of it in turn.
    void place_alone(float w, float h, bool calm);
    // Instead of place(), for the scenes at Count Bleck's castle: he alone, over a dark ground of the app's, in a thin mist.
    void place_dark(float w, float h);
    void place_files(float w, float h);  // place_alone() over the colours of the save files, which whoever draws it has below
    // Instead of place(), in the menu in the game, over a background of its own: Mario between Pixls in `below` (between the
    // menu's buttons, at least `gap` apart), and an enemy who looks in at each side of the card. None of them moves.
    void place_menu(float w, float h, Place card, Place below, float gap);
    void change_menu();  // others come in the menu
    void leave();  // it draws no more: gone() tells the pictures of its figures
    const Picture& cross() const { return backdrop_->cross; }  // once it is ready
    const std::string& lettering() const { return backdrop_->lettering; }  // the same
    bool has_dash() const { return backdrop_->dash != nullptr; }  // the same
    // Dashell as it flies at a time, its nose to the right; x, y: its middle
    void dash(float seconds, float x, float y, float wide, std::vector<Sprite>& out, std::vector<Corner>& corners);
    float card_top() const { return card_top_; }
    void draw(float seconds, std::vector<Sprite>& out, std::vector<Corner>& corners);
    // On the pages Count Bleck flies in front of everything: to be drawn last, after draw() and the card.
    void front(std::vector<Sprite>& out, std::vector<Corner>& corners);
    // the numbers of the pictures that are not needed any more, since the last call
    std::vector<int> gone() { return std::exchange(gone_, {}); }

private:
    struct Walking {
        std::shared_ptr<const Walker> who;
        float start;  // it is in the middle of the page's left edge when the row has come this far
    };
    struct Row {
        std::deque<Walking> figures;  // the first one leads
        float feet = 0, scale = 0;    // scale 0: there is no such row
        float shift = 0;              // so much later it stops
        bool to_left = false, filled = false;  // filled: it has reached the edge that it comes from
    };
    struct Spot {
        float middle = 0, wide = 0, tall = 0;
    };
    Spot spot(Place card, float row_top, const std::vector<Place>& taken) const;
    float peek_scale(const Spot& s, const Walker& f) const;
    void lay_hearts(float low, float middle, bool upright, const std::vector<Place> (&taken)[2]);
    struct Heart {
        float x, y, wide, degrees, frame;
        int colour;
    };
    void add(const Picture& picture, bool adds = false);
    void quad(Place part, float x, float y, float w, float h, float degrees, uint32_t colour);
    void figure(const Walker& who, float time, const Clip& clip, float x, float y, float wide, float degrees = 0, bool mirrored = false, float alpha = 1);
    void draw_hearts(const std::vector<Heart>& all);
    void hearts();
    void peek();
    void flight();
    void squares(const Picture& p, int count, float least, float most, float alpha);
    void hovers();
    void around();
    void ring();
    void stand();
    void look_in();
    void row(Row& r);

    std::vector<Sprite>* out_ = nullptr;  // of the draw() that is going on
    std::vector<Corner>* corners_ = nullptr;
    std::shared_ptr<Studio> studio_;
    std::shared_ptr<const Backdrop> backdrop_;
    Row below_, above_;
    std::shared_ptr<const Walker> guest_;
    std::vector<int> gone_;
    float w_ = 0, h_ = 0, k_ = 1, card_top_ = 0, logo_middle_ = 0, logo_wide_ = 0;
    float logo_half_ = 0, logo_up_ = 0;  // how far what is to be seen of the logo reaches from its middle, of its width and height
    float sky_top_ = 0, sky_tall_ = 0;  // where Count Bleck flies
    bool alone_ = false, calm_ = false, dark_ = false, files_ = false, menu_ = false;
    std::vector<float> laid_;  // what place() was given last
    Place card_, room_;  // the menu's
    float room_gap_ = 0;
    struct Standing {
        std::shared_ptr<const Walker> who;
        Box box;  // of the pose in which it stands
    };
    std::vector<Standing> group_, coming_;
    bool others_ = false;
    struct {
        std::shared_ptr<const Walker> who;
        float height = 0;  // height: 0 at the card's top, 1 at its bottom
        bool leaves = false;
    } side_[2];
    std::mt19937 chance_{std::random_device()()};
    Spot spot_[2];
    struct Way {
        std::vector<std::pair<float, float>> points;  // evenly apart; the right one is mirrored
    } way_[2];
    std::shared_ptr<const Hearts> turning_;
    float hearts_since_ = 0;
    std::vector<std::pair<std::shared_ptr<const Walker>, float>> pixls_;  // and since when each is there
    float heart_ = 0, apart_ = 0;  // how large a heart is, from one to the next
    float seconds_ = -1, now_ = 0;  // the page's clock, and the scene's own one, which stands still while nobody looks
    int visit_ = 0;
};

}  // namespace art
