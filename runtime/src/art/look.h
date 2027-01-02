// The pictures for the pages before the game (scene.h), made from the player's own disc: the title's sky, hills, clouds
// and logo, and the game's figures, which walk and stand.
#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../disc/partition.h"
#include "figure.h"
#include "picture.h"

namespace art {

struct Clip {
    int motion = -1;
    float from = 0, frames = 1;  // 60 a second
    bool loops = false;
    float at(float frame) const;  // the time in its motion
};

struct Place {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

constexpr float kFigureTall = 240, kFigureWide = 400;  // pixels, at most

constexpr int kStanding = 5;  // so many stand in the menu (Scene::place_menu)
constexpr int kPixlCount = 12;

enum Flying { kClosed, kOpens, kPoints, kPointing, kLowers };  // Walker::poses of Count Bleck; his walk has the cape open

struct Walker {
    std::shared_ptr<Figure> figure;
    Picture sheet;
    Clip walk, pose;
    std::vector<Clip> poses;             // what it does when the row stops, in turn; Count Bleck's flights: see Flying
    Box box;                             // of walk and pose, in the game's units
    float wide = 0, tall = 0, low = 0;  // the box in pixels; low: how much of it is below the ground
    bool pixl = false;
};

struct Backdrop {
    Picture sky, hills, clouds, logo;
    Picture hearts;  // the Pure Hearts as the game's menu has them, side by side, each as wide as the picture is high; may be empty
    std::string lettering;  // a font file (lettering.h); empty: the Korean disc has another kind
    std::unique_ptr<Walker> dash;  // Dashell, the head of the progress bar; may be nullptr
    Picture gloom;  // what is behind the book in the game's opening; may be empty
    Picture frame, hole;  // a square as they drift behind the save files: pale, and as a black one with a violet edge, as in the opening; may be empty
    Picture cross;  // the game's red X, over the music button when it is off; may be empty
};

struct Hearts {  // the Pure Hearts as they turn (heart.h)
    Picture sheet;
    static Place at(float frame, bool tint);  // the picture in the sheet for a time, the tint or what comes below it
};

constexpr int kFlying = -1;  // the one who flies across the page: Count Bleck
std::unique_ptr<Walker> make_walker(disc::Partition& disc, int number, const Larger& larger = {});  // one of the cast, or kFlying; nullptr: the disc has other files
std::unique_ptr<Backdrop> make_backdrop(disc::Partition& disc, const std::string& folder, const Larger& larger = {});  // `folder` keeps the lettering ("": it is not kept)

// Makes them on a thread of its own, always a few more than are asked for.
class Studio {
public:
    // Menu: only the figures that Scene::place_menu() shows, others each time, and of the backdrop the cross
    enum class For { Pages, Menu, Calm };
    // `larger`: the game's pictures as the app has redrawn them, all of them, or nothing while it has not
    // Whoever lets go of the last one doesn't wait: it ends by itself once it has read what it is at.
    static std::shared_ptr<Studio> open(std::shared_ptr<disc::Partition> disc, std::string folder, For what = For::Pages, Larger larger = {});
    bool redrawn() const { return (bool)larger_; }
    ~Studio();
    std::shared_ptr<const Backdrop> backdrop();  // nullptr: not yet, or never; once it is there, so are the figures of a whole page
    bool failed() const { return failed_; }      // there will be none
    // the next one for the row, and the next one that looks in from a side; nullptr: not yet
    std::shared_ptr<const Walker> next_walker() { return next(row_); }
    std::shared_ptr<const Walker> next_guest() { return next(guests_); }
    std::shared_ptr<const Walker> flyer();
    std::shared_ptr<const Hearts> hearts();

    // the Pixls as they fly; it begins with them when they are first asked for, and there are more each time
    std::vector<std::shared_ptr<const Walker>> pixls();
    // the numbers of all pictures that it has given to several scenes; those of the figures that it gave to one, that scene tells
    std::vector<int> shared();

private:
    Studio(std::shared_ptr<disc::Partition> disc, std::string folder, For what, Larger larger);
    using Queue = std::deque<std::shared_ptr<const Walker>>;
    std::shared_ptr<const Walker> next(Queue& from);
    void work();
    void work_for_menu(std::shared_ptr<const Backdrop> b);

    const std::shared_ptr<disc::Partition> disc_;
    const std::string folder_;
    const For for_;
    const Larger larger_;
    std::mutex mutex_;
    std::condition_variable wanted_;
    std::shared_ptr<const Backdrop> backdrop_;
    std::shared_ptr<const Walker> flyer_;
    std::shared_ptr<const Hearts> hearts_;
    std::vector<std::shared_ptr<const Walker>> pixls_;
    bool pixls_wanted_ = false;
    Queue row_, guests_;
    static inline std::atomic<int> last_id_ = 0;  // of all studios: the screens may have different ones
    std::atomic<bool> stop_ = false, failed_ = false;
    std::thread thread_;
};

}  // namespace art
