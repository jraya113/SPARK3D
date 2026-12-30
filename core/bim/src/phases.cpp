#include "spark3d/bim/phases.hpp"

#include "spark3d/bim/part_form.hpp"

#include <set>
#include <string>

namespace spark3d::bim {

bool IsSeen(BimPhase part, PhaseView view) {
    switch (view) {
    case PhaseView::Before:
    case PhaseView::Demolition:
        return part != BimPhase::NewConstruction;
    case PhaseView::After:
        return part != BimPhase::Demolished;
    default:
        return true;
    }
}

IfcDocument InPhase(const IfcDocument& building, PhaseView view) {
    IfcDocument seen = building;
    auto& parts = seen.EditElements();
    const auto left = std::erase_if(parts, [view](const auto& part) { return !IsSeen(part.phase, view); });
    std::set<std::string> gone;
    for (auto& part : parts) {
        if (view != PhaseView::Everything && part.phase == BimPhase::Demolished) {
            gone.insert(part.globalId);
            part.phase = BimPhase::Existing; // Walls that are torn down meet the others here.
        }
    }
    if (left > 0 || !gone.empty()) {
        UpdateShapes(seen);
    }
    if (view == PhaseView::Demolition) {
        for (auto& part : seen.EditElements()) {
            part.phase = gone.contains(part.globalId) ? BimPhase::Demolished : part.phase;
        }
    }
    return seen;
}

} // namespace spark3d::bim
