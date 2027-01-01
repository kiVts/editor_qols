#pragma once
namespace logic_focus {
struct Settings {
    bool focus = true;          // hovering a logic node fades the nodes and links that don't connect to it
    int opacity_percent = 50;   // their opacity while faded
    int size_percent = 90;      // logic node size, 100 = the game's own
    int hover_size_percent = 130; // the hovered node, on top of size_percent
};
Settings settings(); // as they are in the mod's settings file now
bool install(const Settings& settings);
}
