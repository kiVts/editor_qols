#pragma once
namespace autosave_thumb {
// The editor's autosave (spawning from the workbench, and every 18,000 editor ticks) without its two full mesh
// rebuilds when GRID LINES is on: the thumbnail is drawn from the editor's current meshes.
bool install();
}
