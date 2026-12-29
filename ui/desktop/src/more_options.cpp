#include "more_options.hpp"

#include "parameter_dialog.hpp"

#include <QPushButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

bool isFolding = false;

} // namespace

QStringList RareInputsOf(document::FeatureType type) {
    using document::FeatureType;
    switch (type) {
    case FeatureType::ExtrudeSketch:
        return {QStringLiteral("taper"), QStringLiteral("start"), QStringLiteral("startOffset"), QStringLiteral("startFace"),
                QStringLiteral("thinWall"), QStringLiteral("thickness"), QStringLiteral("wallSide")};
    case FeatureType::SweepSketch:
        return {QStringLiteral("rail"), QStringLiteral("scaleToRail"), QStringLiteral("twist"), QStringLiteral("taper"),
                QStringLiteral("sizeAndTwist"), QStringLiteral("lawStraight")};
    case FeatureType::LoftSketch:
        return {QStringLiteral("rails"), QStringLiteral("startFace"), QStringLiteral("endFace"), QStringLiteral("centerline")};
    case FeatureType::Hole:
        return {QStringLiteral("threadClass"), QStringLiteral("leftHanded"), QStringLiteral("modeled"), QStringLiteral("pointAngle")};
    case FeatureType::Thread:
        return {QStringLiteral("threadClass"), QStringLiteral("leftHanded"), QStringLiteral("modeled")};
    case FeatureType::Fillet:
        return {QStringLiteral("smooth"), QStringLiteral("variable"), QStringLiteral("radius2"), QStringLiteral("between"),
                QStringLiteral("middleRadius"), QStringLiteral("middleAt"), QStringLiteral("flipped")};
    case FeatureType::Chamfer:
        return {QStringLiteral("partial"), QStringLiteral("partStart"), QStringLiteral("partLength"), QStringLiteral("partFromEnd")};
    case FeatureType::Shell:
        return {QStringLiteral("unequal"), QStringLiteral("otherFaces"), QStringLiteral("otherThickness")};
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
        return {QStringLiteral("leaveOut"), QStringLiteral("copies")};
    case FeatureType::SheetMetalFlange:
        return {QStringLiteral("heightFrom"), QStringLiteral("upright"), QStringLiteral("relief"), QStringLiteral("reliefWidth"),
                QStringLiteral("reliefDepth"), QStringLiteral("miterGap"), QStringLiteral("cornerRelief"), QStringLiteral("cornerSize")};
    default: return {};
    }
}

void MoreOptions::SetFolding(bool on) {
    isFolding = on;
}

bool MoreOptions::IsFolding() {
    return isFolding;
}

void MoreOptions::Fold(ParameterDialog& panel, const QStringList& names) {
    std::map<QWidget*, bool> found;
    for (const auto& name : names) {
        if (auto* input = panel.findChild<QWidget*>(name)) {
            if (const auto shown = panel.IsRowShown(input)) {
                panel.SetShown(input, false);
                found.emplace(input, *shown);
            }
        }
    }
    held_ = std::move(found);
    if (std::any_of(held_.begin(), held_.end(), [](const auto& entry) { return entry.second; })) {
        button_ = panel.AddButton(QStringLiteral("moreOptions"), ParameterDialog::tr("More Options"));
        QObject::connect(button_, &QPushButton::clicked, &panel, [this, &panel]() { Open(panel); });
    }
}

bool MoreOptions::Holds(QWidget* input, bool shown) {
    const auto found = held_.find(input);
    if (found == held_.end()) {
        return false;
    }
    found->second = shown;
    return true;
}

void MoreOptions::Open(ParameterDialog& panel) {
    auto* active = panel.ActiveField();
    for (const auto& [input, shown] : std::exchange(held_, {})) {
        panel.SetShown(input, shown);
    }
    panel.SetShown(button_, false);
    if (active) {
        panel.Activate(active); // A field that comes back would take the selection.
    }
}

} // namespace spark3d::ui::desktop
