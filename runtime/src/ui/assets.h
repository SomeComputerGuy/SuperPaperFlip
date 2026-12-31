#pragma once
#include <string>
#include <string_view>

#include "canvas.h"

namespace ui {

std::string_view asset(const std::string& name);
ImagePtr picture(const std::string& name);
ImagePtr grey_picture(const std::string& name);
ImagePtr jpeg(const std::string& name);  // any thread; it is not kept
ImagePtr picture_file(const std::string& path, int width);  // any thread; at least so wide if the file is
NinePatch nine_patch(const std::string& name);

}  // namespace ui
