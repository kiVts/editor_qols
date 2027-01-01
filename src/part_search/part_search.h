#pragma once

namespace part_search {
bool install();
// The search key (keys/editor_keys.cpp), UI thread. wants: the vehicle editor is in front with none of its own views (load,
// save, workshop, logic editor) over it, and no other text box is in use; in_field: also with the cursor in the search field.
bool wants_search_key(bool in_field);
// Closed: opens with the cursor in the field. Open: the cursor goes into the field, or, already there, it closes.
void search_key();
} // namespace part_search
