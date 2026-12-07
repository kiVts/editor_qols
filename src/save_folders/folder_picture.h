#pragma once
// Save Folders: the folder card's picture file (see tint.h).
#include <string>

namespace save_folders {
// png: the newest vehicle's thumbnail as the menu names it, relative to the game's data folder
// (%APPDATA%\Stormworks), e.g. "data/vehicles/SHIP_GUNSHIP.png". Returns the path of a copy with yellow chevrons,
// "data/editor_qol/folder_thumbs/<name>.png" (made again when the thumbnail is newer), or png itself when it can't.
std::string folder_picture(const std::string& png);
}
