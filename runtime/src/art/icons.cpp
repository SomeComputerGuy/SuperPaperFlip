// SPDX-License-Identifier: MPL-2.0
#include "icons.h"

namespace art {

int first_picture(const Bytes& list, int icon) {
    // each: three numbers, how many pictures, then for each its number and how long it is shown
    if (icon < 0 || icon >= list.u16(0)) return -1;
    const uint32_t at = list.u16(2 + 2 * (uint64_t)icon);
    return list.has(at, 5, 2) && list.u16(at + 6) ? list.u16(at + 8) : -1;
}

Icons read_icons(std::shared_ptr<disc::Partition> disc, Larger larger) {
    struct Files { std::vector<uint8_t> list, pictures; bool read = false; };
    return [disc = std::move(disc), larger = std::move(larger), files = std::make_shared<Files>()](int icon) {
        if (!files->read) files->read = true, disc->file("wicon.bin", files->list), disc->file("wicon.tpl", files->pictures);
        Picture out;
        const int which = first_picture(Bytes(files->list), icon);
        if (which < 0 || !picture(Bytes(files->pictures), (uint32_t)which, larger, 4, out)) return Picture();
        return out;
    };
}

}  // namespace art
