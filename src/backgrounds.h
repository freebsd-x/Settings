#pragma once
// Settings > Wallpaper: the desktop's own backgrounds (core/xserver/data/wallpapers), small, to
// choose from by a click.
#include "xkit/widget.h"
#include <functional>
#include <memory>
#include <string>

namespace settings {

// The folder they're in: installed, or in the source tree; "": not there.
std::string backgroundsFolder();
// Two rows of them; `choose` gets the whole picture's path. Nothing, where there are none.
std::shared_ptr<fbx::xkit::Widget> ownBackgrounds(std::function<void(const std::string&)> choose);

}  // namespace settings
