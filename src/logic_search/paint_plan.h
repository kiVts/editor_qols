#pragma once
#include "logic_match.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace logic_search {

struct Point {
    float x = 0, y = 0;
};
inline bool same_place(Point a, Point b) { return std::fabs(a.x - b.x) < 1e-3f && std::fabs(a.y - b.y) < 1e-3f; }

// A block's height in rows and the height of a pin above the block's place, as the canvas function computes them.
inline int block_rows(int outputs, int visible_inputs) { return std::min(std::max({outputs, visible_inputs, 1}) + 1, 63); }
inline Point pin_at(Point block, int rows, int row, bool output) {
    if (rows < row + 2) return block; // the game puts such a pin at the block's corner, on either side
    return {block.x + (output ? 1.f : 0.f), block.y + float(rows - row - 2) * 0.25f + 0.125f};
}

struct PlannedBlock {
    Point at;
    float alpha = 1;
};
struct PlannedWire {
    Point from, to;
    float alpha = 1;
};

struct Plan {
    std::vector<PlannedBlock> blocks;
    std::vector<PlannedWire> wires;
    size_t next_block = 0, next_wire = 0, missed = 0;
    float alpha = 1;              // of what is drawn until the next plate or wire
    const void* backing = nullptr; // the first mesh after a plate: drawn once per block, again only for the selection box
    bool after_plate = false;

    void clear() {
        blocks.clear();
        wires.clear();
        restart();
    }
    void restart() {
        next_block = next_wire = missed = 0;
        alpha = 1;
        backing = nullptr;
        after_plate = false;
    }
    // A block's plate is drawn at `at`.
    float plate(Point at) {
        after_plate = true;
        for (size_t i = next_block; i < blocks.size(); ++i)
            if (same_place(blocks[i].at, at)) {
                next_block = i + 1;
                return alpha = blocks[i].alpha;
            }
        if (next_block < blocks.size()) ++missed;
        return alpha = 1;
    }
    // Any other mesh.
    float piece(const void* mesh) {
        if (after_plate) {
            after_plate = false;
            backing = mesh;
        } else if (mesh == backing) {
            alpha = 1; // the box around a selection, after the last block
        }
        return alpha;
    }
    float wire(Point from, Point to) {
        for (size_t i = next_wire; i < wires.size(); ++i)
            if (same_place(wires[i].from, from) && same_place(wires[i].to, to)) {
                next_wire = i + 1;
                return alpha = wires[i].alpha;
            }
        return alpha = 1;
    }
    void wire_done() { alpha = 1; }
};

} // namespace logic_search
