// The pictures for the pages before the game (scene.h), made from the player's own disc: the title's sky, hills, clouds
// and logo, and the game's figures as they walk and stand.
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
#include "picture.h"

namespace art {

struct Clip {
    float frames = 1;  // how long it is, 60 a second
    bool loops = false;
    std::vector<Picture> pictures;  // evenly over that time
    const Picture& at(float frame) const;
};

constexpr float kFigureTall = 240, kFigureWide = 400;  // at most

constexpr int kStanding = 5;  // so many stand in the menu (Scene::place_menu)

struct Walker {
    Clip walk, pose;
    float wide = 0, tall = 0, low = 0;  // of all its pictures; low: how much of it is below the ground
    bool pixl = false;
};

struct Backdrop {
    Picture sky, hills, clouds, logo;
    std::array<Picture, 8> hearts;  // the Pure Hearts as the game's menu has them; may be empty
    std::string lettering;  // a font file (lettering.h); empty: the Korean disc has another kind
    Clip dash;      // Dashell as it flies, the head of the progress bar; may be empty
    Picture cross;  // the game's red X, over the music button when it is off; may be empty
};

using Hearts = std::array<Clip, 8>;  // the Pure Hearts as they turn (heart.h)

std::string pack(const Walker& walker, uint64_t key);
std::unique_ptr<Walker> unpack(const Bytes& file, uint64_t key);  // nullptr: another key, or damaged

int cast_size();
constexpr int kFlying = -1;  // the one who flies across the page: Count Bleck
// one of the cast, or kFlying; `folder` keeps it for the next time ("": it is not kept). nullptr: stopped, or the disc has other files.
std::unique_ptr<Walker> make_walker(disc::Partition& disc, int number, const std::string& folder, const std::atomic<bool>& stop);
std::unique_ptr<Backdrop> make_backdrop(disc::Partition& disc, const std::string& folder, const std::atomic<bool>& stop);

// Makes them on a thread of its own, always a few more than are asked for.
class Studio {
public:
    // Menu: only the backdrop and as many figures as Scene::place_menu() shows, others each time
    enum class For { Pages, Menu };
    Studio(std::shared_ptr<disc::Partition> disc, std::string folder, For what = For::Pages);
    ~Studio();
    std::shared_ptr<const Backdrop> backdrop();  // nullptr: not yet, or never
    // the next one for the row, and the next one that looks in from a side; nullptr: not yet
    std::shared_ptr<const Walker> next_walker() { return next(row_); }
    std::shared_ptr<const Walker> next_guest() { return next(guests_); }
    std::shared_ptr<const Walker> flyer();
    std::shared_ptr<const Hearts> hearts();  // the same; if the disc has other files, each is the menu's picture

    // the Pixls as they fly; it begins with them when they are first asked for, and there are more each time
    std::vector<std::shared_ptr<const Clip>> pixls();

private:
    using Queue = std::deque<std::shared_ptr<const Walker>>;
    std::shared_ptr<const Walker> next(Queue& from);
    void work();
    void work_for_menu();
    void number(Picture& p) { p.id = ++last_id_; }

    const std::shared_ptr<disc::Partition> disc_;
    const std::string folder_;
    const For for_;
    std::mutex mutex_;
    std::condition_variable wanted_;
    std::shared_ptr<const Backdrop> backdrop_;
    std::shared_ptr<const Walker> flyer_;
    std::shared_ptr<const Hearts> hearts_;
    std::vector<std::shared_ptr<const Clip>> pixls_;
    bool pixls_wanted_ = false;
    Queue row_, guests_;
    int last_id_ = 0;
    std::atomic<bool> stop_ = false;
    std::thread thread_;
};

}  // namespace art
