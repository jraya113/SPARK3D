#include "undo_names.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_steps.hpp"
#endif

#include <QCoreApplication>

#include <cstddef>

namespace spark3d::ui::desktop {

#ifdef SPARK3D_HAS_SKETCH

namespace {

struct Names {
    Q_DECLARE_TR_FUNCTIONS(UndoNames)
};

QString TextOf(sketch::SketchChange change) {
    using sketch::SketchChange;
    switch (change) {
    case SketchChange::AddedCurve: return Names::tr("curve added");
    case SketchChange::AddedCurves: return Names::tr("curves added");
    case SketchChange::AddedPoint: return Names::tr("point added");
    case SketchChange::AddedDimension: return Names::tr("dimension added");
    case SketchChange::AddedConstraint: return Names::tr("constraint added");
    case SketchChange::AddedText: return Names::tr("text added");
    case SketchChange::AddedPicture: return Names::tr("picture added");
    case SketchChange::ChangedDimension: return Names::tr("dimension changed");
    case SketchChange::RemovedDimension: return Names::tr("dimension deleted");
    case SketchChange::RemovedConstraint: return Names::tr("constraint deleted");
    case SketchChange::Removed: return Names::tr("geometry deleted");
    case SketchChange::Moved: return Names::tr("geometry moved");
    case SketchChange::None:
    case SketchChange::Other: break;
    }
    return Names::tr("change");
}

} // namespace

QString SketchStepText(const std::vector<document::FeatureNode>& before, const std::vector<document::FeatureNode>& after, bool redo) {
    if (before.size() != after.size()) {
        return {};
    }
    QString text;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto& a = before[i];
        const auto& b = after[i];
        if (a.id != b.id) {
            return {};
        }
        if (a.sketch == b.sketch || !a.sketch || !b.sketch) {
            continue;
        }
        const auto change = redo ? sketch::ChangeBetween(*a.sketch, *b.sketch) : sketch::ChangeBetween(*b.sketch, *a.sketch);
        if (change == sketch::SketchChange::None) {
            continue;
        }
        if (!text.isEmpty()) {
            return {}; // A parameter that several sketches use
        }
        text = (redo ? Names::tr("Redid: %1 in %2.") : Names::tr("Undid: %1 in %2.")).arg(TextOf(change), QString::fromStdString(b.name));
    }
    return text;
}

#else

QString SketchStepText(const std::vector<document::FeatureNode>&, const std::vector<document::FeatureNode>&, bool) {
    return {};
}

#endif

} // namespace spark3d::ui::desktop
