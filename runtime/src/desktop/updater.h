#pragma once
#include <memory>
#include <string>

#include "stage.h"
#include "update_load.h"

namespace desktop::updater {

bool pre();        // someone who plays a test version is told about the next one, unless that is turned off
bool usual_pre();  // what pre() is as long as the player has not chosen
inline constexpr const char *kAuto = "auto_update", *kPre = "update_pre", *kWait = "update_wait", *kSkipped = "update_skip", *kPage = "https://github.com/SomeComputerGuy/SuperPaperFlip/releases";

void use(const std::string& data);
void clean_up();

enum class Next { Play, Restart, Quit };
Next at_start(Stage& stage);

class Search {
public:
    explicit Search(bool pre);
    ~Search();
    bool finished() const;
    void go_on_alone();
    update_load::Check result();

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};

bool offered();  // this build has updates
void install_at_restart(const update::Release& release);
bool can_install();
std::string title(const update::Release& release);
std::string about(const update::Release& release);

}  // namespace desktop::updater
