#pragma once
#include <atomic>
#include <memory>
#include <mutex>

#include "quads.h"

namespace desktop {

class MenuPainter : public gfx::DrcPage, Quads {
public:
    explicit MenuPainter(bool over_game = false) : over_game_(over_game) {}
    void show(std::shared_ptr<const ui::Canvas> page);
    bool taken() const { return taken_; }

    bool changed() override;
    void prepare() override;
    bool covers() const override { return now_ != nullptr; }
    bool over_game() const override { return over_game_; }
    void draw(VkCommandBuffer cmd, VkRenderPass pass, VkFormat format, VkExtent2D size) override;

private:
    std::mutex mutex_;
    std::shared_ptr<const ui::Canvas> page_, now_;
    std::atomic<bool> taken_{true};
    const bool over_game_;
};

}  // namespace desktop
