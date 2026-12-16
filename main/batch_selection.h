#ifndef BATCH_SELECTION_H_
#define BATCH_SELECTION_H_

#include <set>
#include <string>
#include <vector>

#include "epaper_ui/list_item.h"

// Multi-selection on the Notes / Todos timelines: while active, each row shows a checkbox
// telling whether it is part of the selection, and actions apply to every selected row.
class BatchSelection {
public:
    bool active() const { return active_; }
    int count() const { return static_cast<int>(ids_.size()); }
    bool Contains(const std::string& id) const { return ids_.count(id) != 0; }
    std::vector<std::string> ids() const { return {ids_.begin(), ids_.end()}; }

    void Start() { active_ = true; }
    void End()
    {
        active_ = false;
        ids_.clear();
    }
    void Clear() { ids_.clear(); }
    // Returns true when the id is selected after the call.
    bool Toggle(const std::string& id)
    {
        if (ids_.erase(id) != 0) {
            return false;
        }
        ids_.insert(id);
        return true;
    }
    // Drops ids that no longer exist (deleted, re-tagged elsewhere).
    void Retain(const std::set<std::string>& existing)
    {
        for (auto it = ids_.begin(); it != ids_.end();) {
            it = existing.count(*it) != 0 ? std::next(it) : ids_.erase(it);
        }
    }

    // Shows the selection checkbox on a row (in place of its usual accessory).
    void Decorate(const std::string& id, epaper_ui::ListItemState* item) const
    {
        if (!active_ || item == nullptr) {
            return;
        }
        item->accessory.kind = epaper_ui::ListItemAccessoryKind::kCheckbox;
        item->accessory.checked = Contains(id);
    }

    // Page title while selecting, e.g. "3 sélectionnées".
    std::string Title() const
    {
        const int n = count();
        if (n == 0) {
            return "Sélection";
        }
        return std::to_string(n) + (n == 1 ? " sélectionnée" : " sélectionnées");
    }

private:
    bool active_ = false;
    std::set<std::string> ids_ = {};
};

#endif  // BATCH_SELECTION_H_
