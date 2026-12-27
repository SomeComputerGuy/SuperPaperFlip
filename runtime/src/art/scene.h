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
    const Picture* picture;  // until the next draw()
    float x, y, w, h;        // x, y: its middle
    float degrees = 0, alpha = 1;
    bool mirrored = false;
};

struct Place {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

class Scene {
public:
    explicit Scene(std::shared_ptr<Studio> studio) : studio_(std::move(studio)) {}
    bool ready();  // its backdrop is there
    // `left`, `right`: the buttons in the corners (w = 0: none); the card is in the middle, below the logo
    void place(float w, float h, Place left, Place right, float card_wide, float card_tall);
    // Instead of place(), for the second screen of a device, which has no card: a row above and one below, the logo between them
    // with the Pixls and the Pure Hearts all around it. Both screens may take their figures from the same studio.
    void place_alone(float w, float h);
    // Instead of place(), behind the menu in the game, which is calm: nothing but the backdrop, some who stand still in `below`
    // (between the menu's buttons), and one who looks in at each side of the card and stays.
    void place_menu(float w, float h, Place card, Place below);
    void leave();  // it draws no more: gone() tells the pictures of its figures
    const Picture& cross() const { return backdrop_->cross; }  // once it is ready
    const std::string& lettering() const { return backdrop_->lettering; }  // the same
    const Clip& dash() const { return backdrop_->dash; }      // the same
    float card_top() const { return card_top_; }
    void draw(float seconds, std::vector<Sprite>& out);
    // the numbers of the pictures that are not needed any more, since the last call
    std::vector<int> gone() { return std::exchange(gone_, {}); }

private:
    struct Walking {
        std::shared_ptr<const Walker> who;
        float start;  // it is in the middle of the page's left edge when the row has come this far
        float since;  // when it was put there
    };
    struct Row {
        std::deque<Walking> figures;  // the first one leads
        float feet = 0, scale = 0;    // scale 0: there is no such row
        float ahead = 0;              // so much earlier it stops
        bool to_left = false, filled = false;  // filled: it has reached the edge that it comes from
    };
    struct Spot {
        float middle = 0, wide = 0, tall = 0;
    };
    Spot spot(Place card, float row_top, const std::vector<Place>& taken) const;
    float peek_scale(const Spot& s, const Walker& f) const;
    void lay_hearts(float low, float middle, bool upright, const std::vector<Place> (&taken)[2]);
    void hearts(std::vector<Sprite>& out);
    void peek(std::vector<Sprite>& out);
    void flight(std::vector<Sprite>& out) const;
    void around(std::vector<Sprite>& out);
    void stand(std::vector<Sprite>& out);
    void look_in(std::vector<Sprite>& out);
    void row(Row& r, std::vector<Sprite>& out);
    void let_go(const std::shared_ptr<const Walker>& who);

    std::shared_ptr<Studio> studio_;
    std::shared_ptr<const Backdrop> backdrop_;
    Row below_, above_;
    std::shared_ptr<const Walker> guest_;
    std::vector<int> gone_;
    float w_ = 0, h_ = 0, k_ = 1, card_top_ = 0, logo_middle_ = 0, logo_wide_ = 0;
    float sky_top_ = 0, sky_tall_ = 0;  // where Count Bleck flies
    bool alone_ = false, menu_ = false;
    Place card_, room_;  // the menu's
    struct Standing {
        std::shared_ptr<const Walker> who;
        Place seen;  // what is to be seen of its picture
    };
    std::vector<Standing> group_;
    struct {
        std::shared_ptr<const Walker> who;
        float since = 0, height = 0;  // height: 0 at the card's top, 1 at its bottom
    } side_[2];
    float group_since_ = 0;
    std::mt19937 chance_{std::random_device()()};
    Spot spot_[2];
    struct Way {
        std::vector<std::pair<float, float>> points;  // evenly apart; the right one is mirrored
    } way_[2];
    std::shared_ptr<const Hearts> turning_;
    float hearts_since_ = 0;
    std::vector<std::pair<std::shared_ptr<const Clip>, float>> pixls_;  // and since when each is there
    float heart_ = 0, apart_ = 0;  // how large a heart is, from one to the next
    float seconds_ = -1, now_ = 0;  // the page's clock, and the scene's own one, which stands still while nobody looks
    int visit_ = 0;
};

}  // namespace art
