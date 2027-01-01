#pragma once
// X-ray's parts, shared by xray.cpp (install, show), spans.cpp (what each chunk mesh holds) and draw.cpp (the editor's
// draw of each chunk mesh).
#include "xray.h"
#include "xray_logic.h"

#include "native_patch.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace xray::detail {
using Ptr = uintptr_t;

// Read out of the game's code at install (xray_patterns.h).
struct Fields {
    int32_t submesh_ring = 0;                    // build's out: its submesh ring
    int32_t submesh_size = 0x90;                 // a submesh
    int32_t indices[logic::kStreams] = {};       // submesh: index count of each stream (its index ring's count)
    int32_t vertices[logic::kStreams] = {};      // submesh: vertex count of each stream (its vertex ring's count)
    int32_t vertex_size = 0x1c;                  // a vertex (the upload's copy)
    int32_t slots[logic::kStreams] = {};         // mesh record: geometry resource of each stream
    int32_t record_size = 0x60;                  // mesh record
    int32_t definition = 0;                      // part: its definition
    int32_t type = 0;                            // definition: component type (xray_logic.h's plain_type)
    int32_t category = 0;                        // definition: category (0: unknown)
    int32_t gl_mesh = 8;                         // geometry resource: its GL mesh (0 until the upload ran)
    int32_t gl_count = 0;                        // GL mesh: index count
};
extern Fields fields;

// True once every hook is in; false again if anything goes wrong at run time. Off: every hook passes straight through.
extern std::atomic<bool> enabled;
void fail(const char* why); // switches X-ray off for good, logs and reports why

bool read_raw(void* out, Ptr from, size_t size);
// The code at `at` matches a masked pattern; with allow_jump also when another mod's detour (a 5-byte jump) replaced its
// first instructions: then the bytes from +8 on must still match.
bool code_at(Ptr at, const char* pattern, bool allow_jump);
template <class T> bool rd(Ptr at, T& out) { return read_raw(&out, at, sizeof(T)); }

// A {data, capacity, head, count} ring as the game keeps them.
struct Ring {
    Ptr data = 0;
    uint32_t capacity = 0, head = 0, count = 0;
    Ptr at(uint32_t i, uint32_t stride) const { return data + Ptr((head + i) % capacity) * stride; }
};
inline bool read_ring(Ptr at, Ring& r) {
    if (!rd(at, r.data) || !rd(at + 8, r.capacity) || !rd(at + 0xc, r.head) || !rd(at + 0x10, r.count)) return false;
    return r.count == 0 || (r.data && r.capacity && r.count <= r.capacity);
}

// spans.cpp
bool install_spans(Ptr build, Ptr parts_hook, Ptr loop_hook, Ptr upload, Ptr release, Ptr vehicle_build,
                   Ptr vehicle_reset, Ptr rebuild, Ptr cull, Ptr step, Ptr release_one);
void set_filter(Mode mode, std::vector<uintptr_t> parts); // parts sorted, no duplicates
void set_box(bool on, std::vector<uintptr_t> inside);     // parts sorted, no duplicates
void set_flash(std::vector<uintptr_t> parts);             // parts sorted, no duplicates
bool structure_part(Ptr part);  // a plain building block (hide-blocks mode); reads the live part
logic::Look look_for(Ptr part); // how a part (tagged) drawn from its own render items looks under the current filter
bool part_hidden(Ptr part);     // a live part of the editor's vehicle is hidden right now (false while X-ray is off)
bool filter_active(); // cheap check without the lock
bool runs_for(Ptr resource, int stream, std::vector<logic::Run>& out, Ptr& seam, std::vector<logic::Run>& seam_out,
              double (&seam_box)[6]);

// draw.cpp
bool install_draw(Ptr mesh_loop, Ptr select_parts, Ptr logic_items);
// A mid-hook at `site` (its `size` bytes as `expected`) that runs only while `flag` (set here) is non-zero; otherwise
// the game's instructions run as they were, at the cost of a compare and two jumps.
bool gated_mid_hook(Ptr site, const uint8_t* expected, size_t size, swml4::patch::Handler handler,
                    volatile uint8_t*& flag);
} // namespace xray::detail
