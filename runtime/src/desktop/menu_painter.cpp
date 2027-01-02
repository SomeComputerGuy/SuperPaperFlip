#include "menu_painter.h"

#include "../live.h"

namespace desktop {
namespace {

constexpr uint64_t kKept = 120;

}  // namespace

void MenuPainter::show(std::shared_ptr<const ui::Canvas> page) {
    {
        std::lock_guard lock(mutex_);
        page_ = std::move(page);
        taken_ = false;
    }
    gfx::set_page(this);
    if (!over_game_) live::show_page();
}

bool MenuPainter::changed() {
    std::lock_guard lock(mutex_);
    if (!page_ && now_) {
        count_++;
        forget(0);
    }
    now_ = page_;
    taken_ = true;
    return true;
}

void MenuPainter::prepare() {
    objects();
    count_++;
    for (const ui::Batch& b : now_->batches()) texture(b.image);
    forget(kKept);
}

void MenuPainter::draw(VkCommandBuffer cmd, VkRenderPass pass, VkFormat format, VkExtent2D size) {
    bind(cmd, pass, format, size, *now_);
    paint(cmd, *now_, size);
}

}  // namespace desktop
