#pragma once
// Search and signal type filter in the microcontroller editor: what does not match is drawn almost invisible.
namespace logic_search {
bool install();

// The search key (editor_qol.search). UI thread.
// The microcontroller editor's logic canvas is the screen in front, and no text box but the search's own is being typed in.
bool wants_search_key();
// Escape in the search's field: the keyboard goes back to the editor. False with the cursor anywhere else. UI thread.
bool leave_field();
void search_key();       // closed: opens with the cursor in the field; open: cursor into the field; there already: closes
}
