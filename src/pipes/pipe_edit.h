#pragma once
#include "pipe_plan.h"
#include "native_editor_edit.h"

namespace smart_piping {
namespace edit = swml4::editor_edit;
class EditBackend : public edit::Backend {
public:
    // Capture the exact old identity; never substitute the selected pipe's
    // settings. Snapshot data is serialized and owns all of its state.
    virtual bool capture(const Part&, edit::Snapshot&) noexcept = 0;
    // Prepare a native replacement from the OLD snapshot, with verified paint
    // correspondence in world faces. Return false if that transfer is unsafe.
    // Neither method may mutate the document or record history.
    virtual bool replacement(const Replacement&, const edit::Snapshot&, edit::Snapshot&) noexcept = 0;
};
struct ApplyResult {
    edit::Result result = edit::Result::no_change;
    size_t prepared = 0;
    std::vector<Cell> unsafe_paint;
};
inline bool at_cell(const edit::Snapshot& snapshot, const Cell& cell) {
    return snapshot.body == cell.body && snapshot.x == cell.x && snapshot.y == cell.y && snapshot.z == cell.z;
}
inline ApplyResult apply(const Plan& plan, const edit::Action& action, EditBackend& backend, edit::Transactions& transactions) {
    ApplyResult result;
    if (!plan.valid) { result.result = edit::Result::invalid; return result; }
    if (transactions.replaying() || !backend.ready(action)) { result.result = edit::Result::unavailable; return result; }
    std::vector<edit::Change> changes(plan.replacements.size());
    // Snapshot EVERY old neighbor before preparing or replacing any of them.
    for (size_t i = 0; i < changes.size(); ++i) {
        auto& replacement = plan.replacements[i];
        if (!backend.capture(replacement.before, changes[i].before) ||
            !at_cell(changes[i].before, replacement.before.cell) || changes[i].before.data.empty()) {
            result.result = edit::Result::unavailable; return result;
        }
    }
    std::vector<edit::Change> prepared;
    prepared.reserve(changes.size());
    for (size_t i = 0; i < changes.size(); ++i) {
        auto& replacement = plan.replacements[i];
        auto& change = changes[i];
        if (!backend.replacement(replacement, change.before, change.after)) {
            result.unsafe_paint.push_back(replacement.before.cell); continue;
        }
        if (!at_cell(change.after, replacement.before.cell) || change.after.data.empty()) {
            result.result = edit::Result::invalid; return result;
        }
        prepared.push_back(std::move(change));
    }
    result.prepared = prepared.size();
    result.result = transactions.commit(action, std::move(prepared), backend);
    return result;
}
}
