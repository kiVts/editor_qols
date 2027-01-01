#pragma once
// Part Search's state shared by the search (part_search.cpp: the editor interface's update, the field, the walk) and
// the panel (panel.cpp: the SDK widgets). Everything here is touched on the UI thread only: the interface's update and
// the SDK's callbacks for it run there, one after the other.
#include "panel_layout.h"

#include <cstdint>
#include <string>

namespace part_search {

struct UiState {
    bool open = false;        // the panel is shown (the column's Search toggle)
    bool editor = false;      // an editor interface is up (the panel has somewhere to be)
    bool covered = false;     // one of the editor's own views (load, save, workshop, logic editor) is open over it
    bool xray = false;        // X-ray is available: the panel offers its modes
    int mode = 1;             // xray::Mode while searching (highlight, hide blocks, only matches)
    bool panel_ready = false; // the panel's widgets exist (the field is made after them)
    bool field_ok = false;    // the field is there
    bool focused = false;     // the field has the keyboard focus
    bool empty = true;        // the field is empty
    bool searching = false;   // text to search for (the walk runs)
    std::string summary;      // the count line
    PanelLayout layout;       // where everything goes
    uint64_t revision = 0;    // bumped when anything the panel shows changes
};
UiState& ui_state();

// From the panel's buttons and the column row.
void toggle_open();
void set_mode(int mode);

// The panel (panel.cpp).
bool panel_install();
// The editor's interface went away (the panel's UNMOUNT): its parts may go with it.
void interface_gone();

} // namespace part_search
