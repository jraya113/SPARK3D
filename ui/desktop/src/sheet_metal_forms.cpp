// The inputs of the sheet metal features. See feature_form.hpp.
#include "feature_form.hpp"

#include "spark3d/document/sheet_metal_body.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

void FeatureForm::SheetFace() {
    if (IsNew()) {
        OnRead([spot = workspace_.FreeSpot()](FeatureNode& f) { f.origin = spot; });
    }
    Positive(param::kWidth, "width", Tr("Width:"), 80.0);
    Positive(param::kLength, "length", Tr("Length:"), 120.0);
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Positive(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0);
    Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
}

void FeatureForm::EdgeFold(bool hem) {
    // The first versions of SPARK3D kept no edge. Such a fold stays at the end of its sheet.
    const bool atEnd = !IsNew() && start_.targetEdgeIds.empty();
    auto* edges = Pick("edges", Tr("Edges:"), Tr("Select straight edges of the sheet"), {Kind::Edge}, true, atEnd);
    Fill(edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    OnRead([edges](FeatureNode& f) {
        if (!edges->items.empty()) {
            f.targetBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
        }
    });

    // A new fold takes the values of the sheet, unless the user changes them.
    sheetmetal::SheetMetalRule rule;
    rule.reliefWidthMm = rule.thicknessMm;
    rule.reliefDepthMm = 1.5 * rule.thicknessMm;
    const auto features = workspace_.session_.ListFeatures();
    const std::string body = !edges->items.empty() ? edges->BodyId() : start_.targetBodyId;
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        if (const auto found = document::FindSheetMetalRule(features, body.empty() ? f->outputBodyId : body)) {
            rule = *found;
            break;
        }
    }

    QComboBox* kind = nullptr;
    QWidget* length = nullptr;
    QWidget* angle = nullptr;
    QWidget* radius = nullptr;
    QWidget* gap = nullptr;
    if (hem) {
        kind = Choice(param::kKind, "kind", Tr("Kind:"),
                      {Tr("Single"), Tr("Teardrop"), Tr("Rolled"), Tr("Double")}, 0);
        length = Positive(param::kLength, "length", Tr("Length:"), 12.0);
        gap = Length(param::kGap, "gap", Tr("Gap:"), 0.5, 0.0);
        radius = Positive(param::kRadius, "radius", Tr("Radius:"), rule.thicknessMm);
        angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 270.0, 1.0, 340.0);
    } else {
        length = Positive(param::kLength, "length", Tr("Height:"), 30.0);
        length->setToolTip(Tr("Measured on the outside, with the bend"));
        angle = Angle(param::kAngleDeg, "angle", Tr("Bend angle:"), 90.0, 1.0, 175.0);
        radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), rule.bendRadiusMm, 0.0);
    }
    Check(param::kFlipped, "flipped", Tr("Fold to the other side"));
    Choice(param::kPosition, "position", Tr("Bend:"),
           {Tr("Starts at the edge"), Tr("Keeps the outer size"), Tr("Keeps the inner size")}, 0);

    auto* extent = Choice(param::kExtent, "extent", Tr("Width:"),
                          {Tr("Whole edge"), Tr("In the middle"), Tr("With offsets")}, 0);
    auto* width = Positive(param::kWidth, "width", Tr("Fold width:"), 20.0);
    auto* start = Length(param::kStartOffset, "startOffset", Tr("Start offset:"), 0.0, 0.0);
    auto* end = Length(param::kEndOffset, "endOffset", Tr("End offset:"), 0.0, 0.0);
    auto* relief = Choice(param::kRelief, "relief", Tr("Relief:"), {Tr("None"), Tr("Straight"), Tr("Round")},
                          hem && atEnd ? 0 : 1);
    relief->setToolTip(Tr("The slot beside a bend that does not reach the end of its edge"));
    auto* reliefWidth = Positive(param::kReliefWidth, "reliefWidth", Tr("Relief width:"), rule.reliefWidthMm);
    auto* reliefDepth = Positive(param::kReliefDepth, "reliefDepth", Tr("Relief depth:"), rule.reliefDepthMm);
    auto* miter = Length(param::kMiterGap, "miterGap", Tr("Corner gap:"), 0.5, 0.0);
    miter->setToolTip(Tr("Between two folds that meet at a corner"));
    OnChange([=, this]() {
        if (kind) {
            const auto now = static_cast<sheetmetal::HemKind>(kind->currentIndex());
            const bool isRolled = now == sheetmetal::HemKind::Rolled;
            panel_.SetShown(length, !isRolled);
            panel_.SetShown(gap, !isRolled);
            panel_.SetShown(radius, isRolled || now == sheetmetal::HemKind::Teardrop);
            panel_.SetShown(angle, isRolled);
        }
        panel_.SetShown(width, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Centered));
        panel_.SetShown(start, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Offsets));
        panel_.SetShown(end, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Offsets));
        const bool cuts = relief->currentIndex() != static_cast<int>(sheetmetal::BendReliefType::None);
        panel_.SetShown(reliefWidth, cuts);
        panel_.SetShown(reliefDepth, cuts);
        panel_.SetShown(miter, edges->items.size() > 1);
    });
}

} // namespace spark3d::ui::desktop
