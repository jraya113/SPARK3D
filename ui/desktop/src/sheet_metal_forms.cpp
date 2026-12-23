// The inputs of the sheet metal features. See feature_form.hpp.
#include "feature_form.hpp"

#include "spark3d/document/sheet_metal_body.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

sheetmetal::SheetMetalRule FeatureForm::RuleOfSheet(const std::string& bodyId) const {
    const auto features = workspace_.session_.ListFeatures();
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        if (const auto found = document::FindSheetMetalRule(features, bodyId.empty() ? f->outputBodyId : bodyId)) {
            return *found;
        }
    }
    sheetmetal::SheetMetalRule rule;
    rule.reliefWidthMm = rule.thicknessMm;
    rule.reliefDepthMm = 1.5 * rule.thicknessMm;
    return rule;
}

void FeatureForm::SheetFace() {
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* outline = panel_.AddChoice(QStringLiteral("outline"), Tr("Outline:"), {Tr("Rectangle")});
    workspace_.AddReferences(outline, FeatureType::Sketch);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    const auto idOf = [outline]() { return outline->currentData().toString().toStdString(); };
    if (IsNew()) {
        const auto last = workspace_.session_.GetFeature(workspace_.lastSketchId_);
        if (last && last->sketch && document::IsClosedProfile(*last->sketch)) {
            outline->setCurrentIndex(std::max(outline->findData(QString::fromStdString(last->id)), 0));
        }
    } else if (!start_.referenceFeatureId.empty()) {
        outline->setCurrentIndex(outline->findData(QString::fromStdString(start_.referenceFeatureId)));
    }
    OnRead([idOf, isNew = IsNew(), spot = workspace_.FreeSpot()](FeatureNode& f) {
        f.referenceFeatureId = idOf();
        if (isNew && f.referenceFeatureId.empty()) {
            f.origin = spot;
        }
    });

    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 80.0);
    auto* length = Positive(param::kLength, "length", Tr("Length:"), 120.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* radius = Positive(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0);
    auto* kFactor = Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("To the other side of the sketch"));

    panel_.SetSection(ParameterDialog::Section::Input);
    auto* result = panel_.AddChoice(QStringLiteral("operation"), Tr("Result:"), {Tr("New sheet"), Tr("Tab on a sheet")});
    auto* body = panel_.AddChoice(QStringLiteral("body"), Tr("Sheet:"), {});
    for (const auto& item : workspace_.session_.ListBodies()) {
        body->addItem(workspace_.NameOfPart(item.id), QString::fromStdString(item.id));
    }
    panel_.SetSection(ParameterDialog::Section::Behavior);
    if (!IsNew()) {
        result->setCurrentIndex(start_.targetBodyId.empty() ? 0 : 1);
        body->setCurrentIndex(std::max(body->findData(QString::fromStdString(start_.targetBodyId)), 0));
    } else if (const auto sketch = workspace_.session_.GetFeature(idOf()); sketch && !sketch->targetBodyId.empty()) {
        // A sketch on a sheet most likely adds to it.
        const int on = body->findData(QString::fromStdString(sketch->targetBodyId));
        const auto features = workspace_.session_.ListFeatures();
        if (on >= 0 && document::FindSheetMetalRule(features, sketch->targetBodyId)) {
            result->setCurrentIndex(1);
            body->setCurrentIndex(on);
        }
    }
    const auto isTab = [=]() { return !idOf().empty() && result->currentIndex() == 1; };
    OnRead([body, isTab](FeatureNode& f) { f.targetBodyId = isTab() ? body->currentData().toString().toStdString() : std::string(); });
    OnChange([=, this]() {
        const bool isRectangle = idOf().empty();
        panel_.SetShown(width, isRectangle);
        panel_.SetShown(length, isRectangle);
        for (QWidget* value : {static_cast<QWidget*>(thickness), static_cast<QWidget*>(radius), static_cast<QWidget*>(kFactor)}) {
            panel_.SetShown(value, !isTab()); // A tab is as thick as its sheet.
        }
        panel_.SetShown(flipped, !isRectangle);
        panel_.SetShown(result, !isRectangle && body->count() > 0);
        panel_.SetShown(body, isTab());
    });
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
    const auto rule = RuleOfSheet(!edges->items.empty() ? edges->BodyId() : start_.targetBodyId);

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

void FeatureForm::SheetContour() {
    Profile(Shape::Open)->setToolTip(Tr("One row of lines and arcs. Sharp corners become bends"));
    Positive(param::kWidth, "width", Tr("Width:"), 50.0);
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    Choice(param::kSide, "side", Tr("Sheet lies:"),
           {Tr("On the left of the sketch"), Tr("On the right of the sketch"), Tr("On both sides, half each")}, 0);
    auto* symmetric = Check(param::kSymmetric, "symmetric", Tr("Half of the width on each side"));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Into the sketch plane"));
    OnChange([=, this]() { panel_.SetShown(flipped, !symmetric->isChecked()); });
}

PickField* FeatureForm::FaceUnderSketch(QComboBox* sketch, const QString& request) {
    auto* face = TargetFace(request);
    if (IsNew()) {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        if (f && !f->targetFaceId.empty() && face->items.empty()) {
            Fill(face, Kind::Face, f->targetBodyId, {f->targetFaceId});
        }
    }
    return face;
}

void FeatureForm::SheetFold() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("A sketch with one line, where the sheet is folded"));
    const auto* face = FaceUnderSketch(sketch, Tr("Select the flat face to fold"));
    Angle(param::kAngleDeg, "angle", Tr("Bend angle:"), 90.0, 1.0, 180.0);
    Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), RuleOfSheet(face->BodyId()).bendRadiusMm, 0.0);
    Choice(param::kPosition, "position", Tr("Line is:"),
           {Tr("In the middle of the bend"), Tr("Where the bend starts"), Tr("Where the bend ends")}, 0);
    Check(param::kFlipped, "flipped", Tr("Fold down"));
    Check(param::kOtherSide, "otherSide", Tr("Move the other side"));
}

void FeatureForm::SheetRip() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("Lines and arcs to cut along"));
    FaceUnderSketch(sketch, Tr("Select the face to cut open"));
    Positive(param::kGap, "gap", Tr("Gap:"), 0.5);
}

void FeatureForm::SheetCorner() {
    TargetFaces(Tr("Wall ends:"), Tr("Select the narrow end faces of two walls"));
    Choice(param::kKind, "kind", Tr("Corner:"),
           {Tr("Mitered"), Tr("First wall over the second"), Tr("Second wall over the first")}, 0);
    Length(param::kGap, "gap", Tr("Gap:"), 0.5, 0.0);
}

void FeatureForm::SheetConvert() {
    TargetFace(Tr("Select the flat face that stays in place"));
    auto* edges = Pick("edges", Tr("Bends:"), Tr("Select the edges to bend, or none to let SPARK3D choose"), {Kind::Edge},
                       true, true);
    Fill(edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    OnRead([edges](FeatureNode& f) { f.targetEdgeIds = edges->Ids(Kind::Edge); });
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    Positive(param::kGap, "gap", Tr("Gap:"), 0.5)->setToolTip(Tr("At the edges that are cut open"));
    Check(param::kFlipped, "flipped", Tr("Put the sheet around the solid"));
}

void FeatureForm::SheetUnfold() {
    TargetFace(Tr("Select the flat face that stays in place"));
    auto* bends = Pick("bends", Tr("Bends:"), Tr("Select round faces of bends, or none to unfold them all"), {Kind::Face},
                       true, true);
    Fill(bends, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    OnRead([bends](FeatureNode& f) { f.targetFaceIds = bends->Ids(Kind::Face); });
}

void FeatureForm::SheetRefold() {
    TargetBody(Tr("Select the sheet with the unfolded bends"));
}

void FeatureForm::SheetPunch() {
    auto* sketch = Profile(Shape::Points);
    sketch->setToolTip(Tr("A sketch with a point for every punch"));
    FaceUnderSketch(sketch, Tr("Select the flat face to punch"));
    auto* kind = Choice(param::kKind, "kind", Tr("Shape:"), {Tr("Round"), Tr("Rectangle"), Tr("Slot"), Tr("Dimple")}, 0);
    auto* length = Positive(param::kLength, "length", Tr("Size:"), 10.0);
    length->setToolTip(Tr("The diameter, or the length along the horizontal axis of the sketch"));
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 5.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 2.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Press down"));
    OnChange([=, this]() {
        const auto now = static_cast<sheetmetal::PunchKind>(kind->currentIndex());
        const bool isDimple = now == sheetmetal::PunchKind::Dimple;
        panel_.SetShown(width, now == sheetmetal::PunchKind::Rectangle || now == sheetmetal::PunchKind::Slot);
        panel_.SetShown(height, isDimple);
        panel_.SetShown(flipped, isDimple);
    });
}

void FeatureForm::SheetRoll() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("One row of lines and arcs beside the axis. Sharp corners become bends"));
    AxisLine(sketch);
    Angle(param::kAngleDeg, "angle", Tr("Angle:"), 180.0, -359.0, 359.0);
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    Choice(param::kSide, "side", Tr("Sheet lies:"),
           {Tr("On the left of the sketch"), Tr("On the right of the sketch"), Tr("On both sides, half each")}, 0);
}

void FeatureForm::SheetLoft() {
    const auto given = [this](std::size_t i) {
        return i < start_.referenceFeatureIds.size() ? start_.referenceFeatureIds[i] : std::string();
    };
    auto* first = SketchChoice("sketch", Tr("First end:"), Shape::Closed, given(0));
    auto* second = SketchChoice("secondSketch", Tr("Second end:"), Shape::Closed, given(1));
    // The last two closed sketches, in the order in which they were drawn
    for (int i = second->currentIndex() - 1; IsNew() && i >= 0; --i) {
        const auto f = workspace_.session_.GetFeature(second->itemData(i).toString().toStdString());
        if (f && f->sketch && document::IsClosedProfile(*f->sketch)) {
            first->setCurrentIndex(i);
            break;
        }
    }
    OnRead([first, second](FeatureNode& f) {
        f.referenceFeatureIds = {first->currentData().toString().toStdString(), second->currentData().toString().toStdString()};
    });
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    Number(param::kCount, "facets", Tr("Flat pieces:"), Unit::Count, 6, 1, 24)->setToolTip(Tr("In a quarter of a round end"));
    Positive(param::kGap, "gap", Tr("Seam gap:"), 0.5);
    Check(param::kFlipped, "flipped", Tr("Put the sheet around the sketches"));
}

} // namespace spark3d::ui::desktop
