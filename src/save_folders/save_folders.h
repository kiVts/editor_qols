#pragma once
// Save Folders: the vehicle editor's Save and Load menus show the game's vehicle groups as folders. A folder card
// (the game's own file card: the newest vehicle's picture as a stack of three, the folder name on top, "Folder" at
// the bottom) opens the folder; New folder and Back cards sit first. Folders are the game's groups in save.xml, a
// subfolder is a group named "Parent/Child", so the game without the mod shows the same vehicles in the same groups.
namespace save_folders {
bool install();
}
