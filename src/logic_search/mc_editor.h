#pragma once
// Logic search: the game's microcontroller editor, read (never written): its blocks, nodes and wires, and their texts through
// the game's own XML writer. UI thread (the game updates and draws the editor there).
#include "logic_match.h"
#include "paint_plan.h"
#include "native_edit/native_edit.h"

#include <string>
#include <vector>

namespace logic_search::mc {
using qol_edit::Ptr;

constexpr uint32_t kCanvasState = 0x13; // the editor's state while the logic canvas is in front

// One thing on the canvas: a logic block, or the block of an input / output node.
struct Piece {
    Ptr block = 0, node = 0;
    int id = 0, type = 0;
    bool operator==(const Piece&) const = default;
};

struct Functions {
    Ptr canvas = 0, draw_mesh = 0, draw_text = 0, draw_wire = 0;
    Ptr over_ui = 0; // (editor, ?, mouse place): whether the mouse is over the editor's own UI and not over the canvas
};
// Finds everything below; false with the reason when the game's code isn't as expected.
bool bind(std::string& why);
const Functions& functions();

uint32_t state(Ptr editor);
Ptr selected(Ptr editor);
Ptr interface_of(Ptr editor);
float properties_width(Ptr editor); // of the properties panel at the left edge; 0 while it isn't there
bool inventory_open(Ptr editor); // the logic block inventory covers the middle of the screen
Ptr renderer(Ptr editor);
bool plate_mesh(Ptr editor, Ptr mesh);

// The blocks and nodes there are, in drawing order. False when they couldn't be read.
bool list(Ptr editor, std::vector<Piece>& out);
// A piece's texts and the types of its visible ports. False: unreadable (it stays unknown and is kept).
bool read(const Piece& piece, std::vector<std::string>& texts, uint8_t& ports);

// The plan of the next drawing: `alpha_of(block)` for each piece in drawing order, `wire_alpha(from, to, type)` for wires.
using AlphaOf = float (*)(Ptr block);
using WireAlpha = float (*)(Ptr from, Ptr to, int type);
bool plan(Ptr editor, Plan& out, AlphaOf alpha_of, WireAlpha wire_alpha);

} // namespace logic_search::mc
