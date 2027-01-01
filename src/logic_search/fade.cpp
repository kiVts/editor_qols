#include "fade.h"

#include "hooks.h"
#include "log.h"

#include <windows.h>

namespace logic_search {
namespace {
using mc::Ptr;
using CanvasDraw = void (*)(Ptr editor, Ptr frame);
using Primitive = void (*)(Ptr renderer, Ptr mesh, Ptr texture, const float* matrix, const uint8_t* colour, float alpha);
using WireDraw = void (*)(Ptr editor, const Point* from, const Point* to, const uint8_t* colour);
CanvasDraw original_canvas{};
Primitive original_mesh{}, original_text{};
WireDraw original_wire{};

Canvas last;
mc::AlphaOf alpha_of{};
mc::WireAlpha wire_alpha{};
DWORD ui_thread = 0; // the thread set_fade() was called on

// Only while the canvas function runs, on its thread.
struct Painting {
    bool on = false;
    Ptr editor = 0, renderer = 0;
    Plan plan;
} now;
bool painting(Ptr renderer) { return now.on && renderer == now.renderer && GetCurrentThreadId() == ui_thread; }

void canvas_hook(Ptr editor, Ptr frame) {
    last.editor = editor;
    ++last.frames;
    last.ms = GetTickCount64();
    const bool fade = alpha_of && wire_alpha && GetCurrentThreadId() == ui_thread && mc::state(editor) == mc::kCanvasState &&
                      mc::plan(editor, now.plan, alpha_of, wire_alpha);
    if (!fade) return original_canvas(editor, frame);
    now.plan.restart();
    now.editor = editor;
    now.renderer = mc::renderer(editor);
    now.on = true;
    original_canvas(editor, frame);
    now.on = false;
    static bool told = false;
    if (!told && (now.plan.next_block != now.plan.blocks.size() || now.plan.missed)) {
        told = true;
        swlog("logic search: the editor drew %zu of %zu blocks where they were expected (%zu elsewhere)", now.plan.next_block,
              now.plan.blocks.size(), now.plan.missed);
    }
}

void mesh_hook(Ptr renderer, Ptr mesh, Ptr texture, const float* matrix, const uint8_t* colour, float alpha) {
    if (painting(renderer))
        alpha *= mc::plate_mesh(now.editor, mesh) ? now.plan.plate({matrix[12], matrix[13]})
                                                  : now.plan.piece(reinterpret_cast<const void*>(mesh));
    original_mesh(renderer, mesh, texture, matrix, colour, alpha);
}
void text_hook(Ptr renderer, Ptr mesh, Ptr texture, const float* matrix, const uint8_t* colour, float alpha) {
    if (painting(renderer)) alpha *= now.plan.alpha;
    original_text(renderer, mesh, texture, matrix, colour, alpha);
}
void wire_hook(Ptr editor, const Point* from, const Point* to, const uint8_t* colour) {
    const bool on = now.on && editor == now.editor && GetCurrentThreadId() == ui_thread;
    if (on) {
        now.plan.wire(*from, *to);
        now.plan.backing = nullptr;
    }
    original_wire(editor, from, to, colour);
    if (on) now.plan.wire_done();
}
} // namespace

const Canvas& canvas() { return last; }
void set_fade(mc::AlphaOf a, mc::WireAlpha w) {
    ui_thread = GetCurrentThreadId();
    alpha_of = a;
    wire_alpha = w;
}

bool install_fade() {
    const mc::Functions& f = mc::functions();
    auto hook = [](Ptr target, auto detour, auto& original) {
        return hook_address(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original));
    };
    return hook(f.draw_mesh, &mesh_hook, original_mesh) && hook(f.draw_text, &text_hook, original_text) &&
           hook(f.draw_wire, &wire_hook, original_wire) && hook(f.canvas, &canvas_hook, original_canvas);
}

} // namespace logic_search
