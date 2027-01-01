// The inputs of the sheet metal features. See feature_form.hpp.
#include "feature_form.hpp"

#include "punch_library.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sheet_metal_style.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

sheetmetal::SheetMetalRule FeatureForm::RuleOfSheet(const std::string& bodyId) const {
    const auto features = workspace_.session_.ListFeatures();
    for (auto f = features.rbegin(); f != features.rend(); ++f) {
        if (auto found = document::FindSheetMetalRule(features, bodyId.empty() ? f->outputBodyId : bodyId)) {
            const auto own = document::SheetRuleFor(workspace_.session_);
            const auto set = [&](double& value, const char* parameter) {
                if (const auto known = document::SheetValueFor(own, parameter, {{}, found->thicknessMm}, SheetFormulas())) {
                    value = known->value;
                }
            };
            set(found->reliefWidthMm, document::kSheetReliefWidth);
            set(found->reliefDepthMm, document::kSheetReliefDepth);
            return *found;
        }
    }
    sheetmetal::SheetMetalRule rule;
    rule.reliefWidthMm = rule.thicknessMm;
    rule.reliefDepthMm = 1.5 * rule.thicknessMm;
    return rule;
}

void FeatureForm::NewSheetFollowsRule(std::initializer_list<std::pair<ValueBox*, const char*>> values) {
    if (IsNew() && document::SheetMetalStyleOf(workspace_.session_)) {
        for (const auto& [box, parameter] : values) {
            box->SetFormula(QString::fromLatin1(parameter));
        }
    }
}

document::FormulaValue FeatureForm::SheetFormulas() const {
    return [this](const std::string& formula) -> std::optional<double> {
        const auto result = workspace_.session_.EvaluateFormula(formula);
        return result ? std::optional(result.value) : std::nullopt;
    };
}

void FeatureForm::SheetFollowsThickness(ValueBox* thickness, std::vector<std::pair<ValueBox*, const char*>> values) {
    struct Follower {
        ValueBox* box;
        const char* parameter;
        bool follows;
        document::SheetValue shown; // As this function left it
    };
    struct State {
        document::SheetValue thickness;
        std::vector<Follower> followers;
    };
    const auto read = [](const ValueBox* box) { return document::SheetValue{box->Formula().toStdString(), box->value()}; };
    const auto rule = document::SheetRuleFor(workspace_.session_, workspace_.activeMaterialName_.toStdString());
    const auto wanted = [this, rule](const char* parameter, const document::SheetValue& t) {
        return document::SheetValueFor(rule, parameter, t, SheetFormulas());
    };
    const auto put = [read](Follower& f, const document::SheetValue& value) {
        f.box->SetNumber(value.value);
        if (!value.formula.empty()) {
            f.box->SetFormula(QString::fromStdString(value.formula));
        }
        f.shown = read(f.box);
    };
    NewSheetFollowsRule({{thickness, document::kSheetThickness}});
    auto state = std::make_shared<State>();
    state->thickness = read(thickness);
    for (const auto& [box, parameter] : values) {
        auto& f = state->followers.emplace_back(Follower{box, parameter, IsNew(), read(box)});
        if (const auto value = wanted(parameter, state->thickness)) {
            if (IsNew()) {
                put(f, *value);
            } else {
                f.follows = document::IsSameSheetValue(f.shown, *value);
            }
        }
    }
    OnChange([=]() {
        const auto now = read(thickness);
        const bool changed = now.formula != state->thickness.formula || now.value != state->thickness.value;
        state->thickness = now;
        for (auto& f : state->followers) {
            const auto shown = read(f.box);
            f.follows = f.follows && shown.formula == f.shown.formula && shown.value == f.shown.value;
            if (const auto value = f.follows && changed ? wanted(f.parameter, now) : std::nullopt) {
                put(f, *value);
            }
        }
    });
}

void FeatureForm::FollowRule(const std::string& bodyId, std::initializer_list<std::pair<ValueBox*, const char*>> values) {
    const auto features = workspace_.session_.ListFeatures();
    std::string body = bodyId;
    for (auto f = features.rbegin(); f != features.rend() && body.empty(); ++f) {
        if (document::SheetMakerOf(features, f->outputBodyId)) {
            body = f->outputBodyId;
        }
    }
    if (document::FollowsSheetMetalStyle(features, body)) {
        NewSheetFollowsRule(values);
    }
}

void FeatureForm::SheetFace() {
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* outline = panel_.AddChoice(QStringLiteral("outline"), Tr("Outline:"), {Tr("Rectangle")});
    workspace_.AddReferences(outline, FeatureType::Sketch);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    const auto idOf = [outline]() { return outline->currentData().toString().toStdString(); };
    if (IsNew()) {
        // The last closed sketch, or else the newest one that nothing was made from yet
        const auto isClosed = [this](const std::string& id) {
            const auto f = workspace_.session_.GetFeature(id);
            return f && f->sketch && document::IsClosedProfile(*f->sketch);
        };
        int best = isClosed(workspace_.lastSketchId_) ? outline->findData(QString::fromStdString(workspace_.lastSketchId_)) : 0;
        for (int i = outline->count() - 1; best <= 0 && i > 0; --i) {
            if (const auto id = outline->itemData(i).toString().toStdString(); isClosed(id) && !workspace_.IsSketchUsed(id)) {
                best = i;
            }
        }
        outline->setCurrentIndex(std::max(best, 0));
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
    SheetFollowsThickness(thickness, {{radius, document::kSheetBendRadius}, {kFactor, document::kSheetKFactor}});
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
    const auto sheet = !edges->items.empty() ? edges->BodyId() : start_.targetBodyId;
    const auto rule = RuleOfSheet(sheet);
    const auto style = document::SheetMetalStyleOf(workspace_.session_).value_or(document::SheetMetalStyle{});

    QComboBox* kind = nullptr;
    ValueBox* length = nullptr;
    ValueBox* angle = nullptr;
    ValueBox* radius = nullptr;
    QWidget* gap = nullptr;
    QComboBox* heightExtent = nullptr;
    QComboBox* heightFrom = nullptr;
    QCheckBox* upright = nullptr;
    PickField* endFace = nullptr;
    if (hem) {
        kind = Choice(param::kKind, "kind", Tr("Kind:"),
                      {Tr("Single"), Tr("Teardrop"), Tr("Rolled"), Tr("Double"), Tr("Rope")}, 0);
        length = Positive(param::kLength, "length", Tr("Length:"), 12.0);
        gap = Length(param::kGap, "gap", Tr("Gap:"), 0.5, 0.0);
        radius = Positive(param::kRadius, "radius", Tr("Radius:"), rule.thicknessMm);
        angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 270.0, 1.0, 340.0);
    } else {
        endFace = ToolFace("endFace", Tr("To:"), Tr("Select the flat face to end at"));
        heightExtent = Choice(param::kHeightExtent, "heightExtent", Tr("Height goes:"),
                              {Tr("Distance"), Tr("To: up to a face")}, 0);
        AsIcons(heightExtent, {"extent-distance", "extent-to-face"});
        length = Positive(param::kLength, "length", Tr("Height:"), 30.0);
        heightFrom = Choice(param::kHeightFrom, "heightFrom", Tr("Measured from:"),
                            {Tr("Outer faces: where they meet"), Tr("Inner faces: where they meet"),
                             Tr("End of the bend: only the flat piece")}, 0);
        AsIcons(heightFrom, {"height-outer-faces", "height-inner-faces", "height-bend-end"});
        angle = Angle(param::kAngleDeg, "angle", Tr("Bend angle:"), 90.0, 1.0, 175.0);
        upright = Check(param::kUpright, "upright", Tr("Measure the height square to the sheet"));
        radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), rule.bendRadiusMm, 0.0);
    }
    Check(param::kFlipped, "flipped", Tr("Fold to the other side"));
    AsIcons(Choice(param::kPosition, "position", Tr("Bend:"),
                   {Tr("Starts at the edge"), Tr("Keeps the outer size"), Tr("Keeps the inner size")}, 0),
            {"bend-from-edge", "bend-inside-edge", "bend-outside-edge"});

    auto* extent = Choice(param::kExtent, "extent", Tr("Width:"),
                          {Tr("Whole edge"), Tr("In the middle"), Tr("With offsets")}, 0);
    auto* width = Positive(param::kWidth, "width", Tr("Fold width:"), 20.0);
    auto* start = Length(param::kStartOffset, "startOffset", Tr("Start offset:"), 0.0, 0.0);
    auto* end = Length(param::kEndOffset, "endOffset", Tr("End offset:"), 0.0, 0.0);
    auto* relief = Choice(param::kRelief, "relief", Tr("Relief:"), {Tr("None"), Tr("Straight"), Tr("Round")},
                          hem && atEnd ? 0 : style.relief);
    relief->setToolTip(Tr("The slot beside a bend that does not reach the end of its edge"));
    auto* reliefWidth = Positive(param::kReliefWidth, "reliefWidth", Tr("Relief width:"), rule.reliefWidthMm);
    auto* reliefDepth = Positive(param::kReliefDepth, "reliefDepth", Tr("Relief depth:"), rule.reliefDepthMm);
    auto* miter = Length(param::kMiterGap, "miterGap", Tr("Corner gap:"), 0.5, 0.0);
    miter->setToolTip(Tr("Between two folds that meet at a corner"));
    QComboBox* corner = nullptr;
    ValueBox* cornerSize = nullptr;
    if (!hem) {
        corner = Choice(param::kCornerRelief, "cornerRelief", Tr("Corner relief:"), {Tr("None"), Tr("Round"), Tr("Square")}, style.cornerRelief);
        corner->setToolTip(Tr("The hole where two bends meet at a corner of the sheet"));
        const auto size = document::SheetValueFor(document::SheetRuleFor(workspace_.session_), document::kSheetCornerSize,
                                                  {{}, rule.thicknessMm}, SheetFormulas());
        cornerSize = Positive(param::kCornerSize, "cornerSize", Tr("Corner size:"), size ? size->value : 4.0 * rule.thicknessMm);
        FollowRule(sheet, {{radius, document::kSheetBendRadius}, {cornerSize, document::kSheetCornerSize}});
    }
    FollowRule(sheet, {{reliefWidth, document::kSheetReliefWidth}, {reliefDepth, document::kSheetReliefDepth}, {miter, document::kSheetGap}});
    FoldArrows(length, angle, upright, width, start, end);
    OnChange([=, this]() {
        if (heightExtent) {
            const bool toFace = heightExtent->currentIndex() == 1;
            panel_.SetShown(endFace->button, toFace);
            panel_.SetShown(length, !toFace);
            panel_.SetShown(heightFrom, !toFace);
            panel_.SetShown(upright, !toFace && std::abs(angle->value() - 90.0) > 1.0e-6);
        }
        if (kind) {
            const auto now = static_cast<sheetmetal::HemKind>(kind->currentIndex());
            const bool isRolled = now == sheetmetal::HemKind::Rolled;
            panel_.SetShown(length, !isRolled);
            panel_.SetShown(gap, !isRolled);
            panel_.SetShown(radius, isRolled || now == sheetmetal::HemKind::Teardrop || now == sheetmetal::HemKind::Rope);
            panel_.SetShown(angle, isRolled);
        }
        panel_.SetShown(width, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Centered));
        panel_.SetShown(start, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Offsets));
        panel_.SetShown(end, extent->currentIndex() == static_cast<int>(sheetmetal::FlangeWidth::Offsets));
        const bool cuts = relief->currentIndex() != static_cast<int>(sheetmetal::BendReliefType::None);
        panel_.SetShown(reliefWidth, cuts);
        panel_.SetShown(reliefDepth, cuts);
        panel_.SetShown(miter, edges->items.size() > 1);
        if (corner) {
            panel_.SetShown(corner, edges->items.size() > 1);
            panel_.SetShown(cornerSize, edges->items.size() > 1 && corner->currentIndex() > 0);
        }
    });
}

void FeatureForm::FoldArrows(ValueBox* length, ValueBox* angle, const QCheckBox* upright, ValueBox* width,
                             ValueBox* start, ValueBox* end) {
    using kernel::Vec3;
    const auto path = [this]() { return document::FoldPathOf(workspace_.session_, Read()); };
    const auto between = [](const Vec3& a, const Vec3& b) { return Vec3{b.x - a.x, b.y - a.y, b.z - a.z}; };
    const auto lengthOf = [](const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
    const auto arrow = [](const Vec3& from, const Vec3& way, double value) {
        viewport::Handle handle;
        handle.origin = from;
        handle.direction = way;
        handle.value = value;
        return handle;
    };
    AddArrow("length", length, [=]() -> std::optional<viewport::Handle> {
        const auto fold = path();
        if (!fold) {
            return std::nullopt;
        }
        const Vec3 way = upright && upright->isChecked() ? fold.value.up : fold.value.way;
        const Vec3& tip = fold.value.outsideTip;
        const double h = length->value();
        return arrow({tip.x - way.x * h, tip.y - way.y * h, tip.z - way.z * h}, way, h);
    });
    AddArrow("angle", angle, [=]() -> std::optional<viewport::Handle> {
        const auto fold = path();
        if (!fold) {
            return std::nullopt;
        }
        // Halfway up the wall, so that it stays clear of the arrow for the height
        const auto& [axis, flat, way, inside, outside, up, first, last] = fold.value;
        const double reach = 0.5 * lengthOf(between(axis.origin, outside));
        return AroundAxis(axis, {axis.origin.x + flat.x * reach, axis.origin.y + flat.y * reach, axis.origin.z + flat.z * reach},
                          angle->value());
    });
    const auto alongEdge = [=](double from, double turn, double value, double travel) -> std::optional<viewport::Handle> {
        const auto fold = path();
        if (!fold) {
            return std::nullopt;
        }
        const Vec3& a = fold.value.edgeStart;
        const Vec3 whole = between(a, fold.value.edgeEnd);
        const double scale = turn / lengthOf(whole);
        auto handle = arrow({a.x + whole.x * from, a.y + whole.y * from, a.z + whole.z * from},
                            {whole.x * scale, whole.y * scale, whole.z * scale}, value);
        handle.travel = travel;
        return handle;
    };
    AddArrow("width", width, [=]() { return alongEdge(0.5, 1.0, width->value(), 0.5); });
    AddArrow("startOffset", start, [=]() { return alongEdge(0.0, 1.0, start->value(), 1.0); });
    AddArrow("endOffset", end, [=]() { return alongEdge(1.0, -1.0, end->value(), 1.0); });
}

void FeatureForm::SheetContour() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("One row of lines and arcs. Sharp corners become bends"));
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 50.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    auto* kFactor = Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    SheetFollowsThickness(thickness, {{radius, document::kSheetBendRadius}, {kFactor, document::kSheetKFactor}});
    Choice(param::kSide, "side", Tr("Sheet lies:"),
           {Tr("On the left of the sketch"), Tr("On the right of the sketch"), Tr("On both sides, half each")}, 0);
    auto* symmetric = Check(param::kSymmetric, "symmetric", Tr("Half of the width on each side"));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Into the sketch plane"));
    AddArrow("width", width, [=, this]() -> std::optional<viewport::Handle> {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const auto profile = f && f->sketch ? document::ProfileOf(*f->sketch) : std::vector<kernel::ProfileCurve>{};
        if (profile.empty() || profile.front().points.empty()) {
            return std::nullopt;
        }
        const bool into = flipped->isChecked() && !symmetric->isChecked();
        auto handle = OnPlane(f->plane, profile.front().points.front().u, profile.front().points.front().v, -1);
        const auto& n = f->plane.normal;
        handle.direction = into ? kernel::Vec3{-n.x, -n.y, -n.z} : n;
        handle.value = width->value();
        handle.travel = symmetric->isChecked() ? 0.5 : 1.0;
        return handle;
    });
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
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), RuleOfSheet(face->BodyId()).bendRadiusMm, 0.0);
    FollowRule(face->BodyId(), {{radius, document::kSheetBendRadius}});
    Choice(param::kPosition, "position", Tr("Line is:"),
           {Tr("In the middle of the bend"), Tr("Where the bend starts"), Tr("Where the bend ends")}, 0);
    Check(param::kFlipped, "flipped", Tr("Fold down"));
    Check(param::kOtherSide, "otherSide", Tr("Move the other side"));
}

void FeatureForm::SheetRip() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("Lines and arcs to cut along"));
    const auto* face = FaceUnderSketch(sketch, Tr("Select the face to cut open"));
    FollowRule(face->BodyId(), {{Positive(param::kGap, "gap", Tr("Gap:"), 0.5), document::kSheetGap}});
}

void FeatureForm::SheetJoin() {
    auto* first = Pick("firstEdge", Tr("First edge:"), Tr("Select an edge of a sheet"), {Kind::Edge});
    if (!start_.targetEdgeIds.empty()) {
        Fill(first, Kind::Edge, start_.targetBodyId, {start_.targetEdgeIds.front()});
    }
    auto* second = Pick("secondEdge", Tr("Second edge:"), Tr("Select the edge to join it with"), {Kind::Edge});
    if (!start_.toolFaceId.empty()) {
        Fill(second, Kind::Edge, start_.toolBodyId, {start_.toolFaceId});
    }
    OnRead([first, second](FeatureNode& f) {
        f.targetBodyId = first->BodyId();
        f.targetEdgeIds = first->Ids(Kind::Edge);
        f.toolBodyId = second->BodyId();
        f.toolFaceId = second->FirstId();
    });
    const auto rule = RuleOfSheet(first->BodyId());
    auto* shape = Choice(param::kKind, "kind", Tr("Parallel sheets:"),
                         {Tr("Right angles: a wall square to both"), Tr("45 degrees: a slanted wall"),
                          Tr("Edge to edge: a wall straight between them"), Tr("Full radius: one round bend")}, 0);
    AsIcons(shape, {"join-right-angles", "join-slanted", "join-edge-to-edge", "join-full-radius"});
    shape->setToolTip(Tr("Sheets at an angle always get one bend"));
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), rule.bendRadiusMm, 0.0);
    const auto style = document::SheetMetalStyleOf(workspace_.session_).value_or(document::SheetMetalStyle{});
    auto* relief = Choice(param::kRelief, "relief", Tr("Relief:"), {Tr("None"), Tr("Straight"), Tr("Round")}, style.relief);
    relief->setToolTip(Tr("The slot beside a bend where the sheet goes on"));
    auto* width = Positive(param::kReliefWidth, "reliefWidth", Tr("Relief width:"), rule.reliefWidthMm);
    auto* depth = Positive(param::kReliefDepth, "reliefDepth", Tr("Relief depth:"), rule.reliefDepthMm);
    FollowRule(first->BodyId(), {{radius, document::kSheetBendRadius}, {width, document::kSheetReliefWidth}, {depth, document::kSheetReliefDepth}});
    OnChange([=, this]() {
        panel_.SetShown(width, relief->currentIndex() > 0);
        panel_.SetShown(depth, relief->currentIndex() > 0);
    });
}

void FeatureForm::SheetCut() {
    auto* sketch = Profile();
    Areas(sketch);
    const auto* face = FaceUnderSketch(sketch, Tr("Select the flat face to cut into"));
    auto* extent = Choice(param::kExtent, "extent", Tr("Depth goes:"),
                          {Tr("Sheet: through its thickness"), Tr("Distance"), Tr("Through All")}, 0);
    AsIcons(extent, {"extent-sheet", "extent-distance", "extent-through-all"});
    auto* depth = Positive(param::kDepth, "depth", Tr("Depth:"), RuleOfSheet(face->BodyId()).thicknessMm);
    auto* across = Check(param::kAcrossBends, "acrossBends", Tr("Cut across bends"));
    across->setToolTip(Tr("Unfolds the sheet, cuts it and folds it again"));
    OnChange([=, this]() {
        panel_.SetShown(depth, extent->currentIndex() == 1);
        panel_.SetShown(across, extent->currentIndex() == 0);
    });
}

void FeatureForm::SheetCorner() {
    const auto* walls = TargetFaces(Tr("Wall ends:"), Tr("Select the narrow end faces of two walls"));
    auto* kind = Choice(param::kKind, "kind", Tr("Corner:"),
                        {Tr("Mitered"), Tr("First wall over the second"), Tr("Second wall over the first")}, 0);
    FollowRule(walls->BodyId(), {{Length(param::kGap, "gap", Tr("Gap:"), 0.5, 0.0), document::kSheetGap}});
    auto* overlap = Number(param::kOverlap, "overlap", Tr("Overlap:"), Unit::Ratio, 1.0, 0.0, 1.0);
    overlap->setToolTip(Tr("How much of the other wall's thickness is covered: 1 is all of it, 0 none"));
    OnChange([=, this]() { panel_.SetShown(overlap, kind->currentIndex() > 0); });
}

void FeatureForm::SheetConvert() {
    TargetFace(Tr("Select the flat face that stays in place"));
    auto* edges = Pick("edges", Tr("Bends:"), Tr("Select the edges to bend, or none to let Spark Designer choose"), {Kind::Edge},
                       true, true);
    Fill(edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    OnRead([edges](FeatureNode& f) { f.targetEdgeIds = edges->Ids(Kind::Edge); });
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    auto* kFactor = Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    SheetFollowsThickness(thickness, {{radius, document::kSheetBendRadius}, {kFactor, document::kSheetKFactor}});
    auto* gap = Positive(param::kGap, "gap", Tr("Gap:"), 0.5);
    gap->setToolTip(Tr("At the edges that are cut open"));
    NewSheetFollowsRule({{gap, document::kSheetGap}});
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
    auto* kind = Choice(param::kKind, "kind", Tr("Shape:"),
                        {Tr("Round"), Tr("Rectangle"), Tr("Slot"), Tr("Dimple"), Tr("Own shape")}, 0);
    auto* length = Positive(param::kLength, "length", Tr("Size:"), 10.0);
    length->setToolTip(Tr("The diameter, or the length along the horizontal axis of the sketch"));
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 5.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 2.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Press down"));

    // Own shapes: the one of this punch, those that the user keeps, and closed sketches of this part.
    using Outline = std::shared_ptr<const document::SketchData>;
    struct Shapes {
        std::vector<Outline> outlines;
        int kept = 0; // Those from the library. They come after the one of this punch
    };
    auto* shape = panel_.AddChoice(QStringLiteral("punch"), Tr("Punch:"), {});
    shape->setToolTip(Tr("The first loose point of its sketch is the center of the punch, or else the middle of the outline"));
    auto shapes = std::make_shared<Shapes>();
    const int own = start_.sketch ? 1 : 0;
    const auto list = [=, this](int chosen) {
        const QSignalBlocker quiet(shape);
        shape->clear();
        shapes->outlines.clear();
        const auto add = [&](const QString& name, Outline outline) {
            shape->addItem(name);
            shapes->outlines.push_back(std::move(outline));
        };
        if (start_.sketch) {
            add(Tr("As it is now"), start_.sketch);
        }
        const auto library = KeptPunches();
        for (const auto& punch : library) {
            add(punch.name, std::make_shared<const document::SketchData>(punch.outline));
        }
        shapes->kept = static_cast<int>(library.size());
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (f.type == document::FeatureType::Sketch && document::IsActive(f) && f.sketch && document::IsClosedProfile(*f.sketch)) {
                add(Tr("%1 of this part").arg(QString::fromStdString(f.name.empty() ? f.id : f.name)),
                    std::make_shared<const document::SketchData>(OutlineOnly(*f.sketch)));
            }
        }
        shape->setCurrentIndex(shape->count() > 0 ? std::clamp(chosen, 0, shape->count() - 1) : -1);
    };
    list(0);
    auto* name = panel_.AddText(QStringLiteral("punchName"), Tr("Name:"), {});
    auto* keep = panel_.AddButton(QStringLiteral("keepPunch"), Tr("Keep Punch"));
    keep->setToolTip(Tr("Offers this shape in every part"));
    auto* remove = panel_.AddButton(QStringLiteral("removePunch"), Tr("Remove Punch from the List"));
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Turned by:"), 0.0, -360.0, 360.0);

    const auto isKept = [=]() { return shape->currentIndex() >= own && shape->currentIndex() < own + shapes->kept; };
    const auto refresh = [=, this]() {
        const auto now = static_cast<sheetmetal::PunchKind>(kind->currentIndex());
        const bool isDimple = now == sheetmetal::PunchKind::Dimple;
        const bool isOwn = now == sheetmetal::PunchKind::Outline;
        const bool isRound = isDimple || now == sheetmetal::PunchKind::Round;
        panel_.SetShown(length, !isOwn);
        panel_.SetShown(width, now == sheetmetal::PunchKind::Rectangle || now == sheetmetal::PunchKind::Slot);
        panel_.SetShown(height, isDimple);
        panel_.SetShown(flipped, isDimple);
        panel_.SetShown(angle, !isRound);
        panel_.SetShown(shape, isOwn);
        const bool canKeep = isOwn && shape->count() > 0 && !isKept();
        panel_.SetShown(name, canKeep);
        panel_.SetShown(keep, canKeep);
        keep->setEnabled(!name->text().trimmed().isEmpty());
        panel_.SetShown(remove, isOwn && isKept());
        panel_.SetMessage(isOwn && shape->count() == 0 ? Tr("Draw the shape as a closed sketch first, on any plane.") : QString());
    };
    QObject::connect(name, &QLineEdit::textChanged, &panel_, refresh);
    QObject::connect(keep, &QPushButton::clicked, &panel_, [=]() {
        auto library = KeptPunches();
        const QString wanted = name->text().trimmed();
        std::erase_if(library, [&](const KeptPunch& punch) { return punch.name == wanted; });
        library.push_back({wanted, *shapes->outlines.at(static_cast<std::size_t>(shape->currentIndex()))});
        KeepPunches(library);
        name->clear();
        list(own + static_cast<int>(library.size()) - 1);
        refresh();
    });
    QObject::connect(remove, &QPushButton::clicked, &panel_, [=]() {
        auto library = KeptPunches();
        const int at = shape->currentIndex() - own;
        if (at >= 0 && at < static_cast<int>(library.size())) {
            library.erase(library.begin() + at);
            KeepPunches(library);
        }
        list(0);
        refresh();
    });
    OnRead([=](FeatureNode& f) {
        const int at = shape->currentIndex();
        const bool isOwn = static_cast<sheetmetal::PunchKind>(kind->currentIndex()) == sheetmetal::PunchKind::Outline;
        f.sketch = isOwn && at >= 0 ? shapes->outlines.at(static_cast<std::size_t>(at)) : nullptr;
    });
    OnChange(refresh);
}

void FeatureForm::SheetSideFace() {
    TargetFace(Tr("Select a flat face on the side to show"));
}

void FeatureForm::SheetMark() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("Straight lines on a flat face of the folded part"));
    const auto* face = FaceUnderSketch(sketch, Tr("Select the flat face with the lines"));
    Angle(param::kAngleDeg, "angle", Tr("Bend angle:"), 90.0, 0.0, 180.0);
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), RuleOfSheet(face->BodyId()).bendRadiusMm, 0.0);
    FollowRule(face->BodyId(), {{radius, document::kSheetBendRadius}});
    Check(param::kFlipped, "flipped", Tr("Down, away from this side"));
}

void FeatureForm::SheetRoll() {
    auto* sketch = Profile(Shape::Open);
    sketch->setToolTip(Tr("One row of lines and arcs beside the axis. Sharp corners become bends"));
    AxisLine(sketch);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 180.0, -359.0, 359.0);
    AddArrow("angle", angle, [=, this]() -> std::optional<viewport::Handle> {
        const auto f = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const auto axis = f && f->sketch ? document::SketchAxis(Read(), *f) : kernel::Result<kernel::Axis3>::Failure("");
        const auto profile = f && f->sketch ? document::ProfileOf(*f->sketch) : std::vector<kernel::ProfileCurve>{};
        if (!axis || profile.empty() || profile.front().points.empty()) {
            return std::nullopt;
        }
        const auto& at = profile.front().points.front();
        return AroundAxis(axis.value, OnPlane(f->plane, at.u, at.v, 0).origin, angle->value());
    });
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    auto* kFactor = Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    SheetFollowsThickness(thickness, {{radius, document::kSheetBendRadius}, {kFactor, document::kSheetKFactor}});
    Choice(param::kSide, "side", Tr("Sheet lies:"),
           {Tr("On the left of the sketch"), Tr("On the right of the sketch"), Tr("On both sides, half each")}, 0);
}

void FeatureForm::SheetLoft() {
    const auto given = [this](std::size_t i) {
        return i < start_.referenceFeatureIds.size() ? start_.referenceFeatureIds[i] : std::string();
    };
    auto* first = SketchChoice("sketch", Tr("First end:"), Shape::Lines, given(0));
    auto* second = SketchChoice("secondSketch", Tr("Second end:"), Shape::Lines, given(1));
    const auto isOpen = [this](const QString& id) {
        const auto f = workspace_.session_.GetFeature(id.toStdString());
        return f && f->sketch && !document::ProfileOf(*f->sketch).empty() ? std::optional(!document::IsClosedProfile(*f->sketch))
                                                                          : std::nullopt;
    };
    // The last two sketches that are both closed or both open, in the order in which they were drawn
    for (int i = second->currentIndex() - 1; IsNew() && i >= 0; --i) {
        const auto open = isOpen(second->itemData(i).toString());
        if (open && open == isOpen(second->currentData().toString())) {
            first->setCurrentIndex(i);
            break;
        }
    }
    OnRead([first, second](FeatureNode& f) {
        f.referenceFeatureIds = {first->currentData().toString().toStdString(), second->currentData().toString().toStdString()};
    });
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* radius = Length(param::kBendRadius, "bendRadius", Tr("Bend radius:"), 2.0, 0.0);
    auto* kFactor = Number(param::kKFactor, "kFactor", Tr("K-factor:"), Unit::Ratio, 0.44, 0.0, 1.0);
    SheetFollowsThickness(thickness, {{radius, document::kSheetBendRadius}, {kFactor, document::kSheetKFactor}});
    Number(param::kCount, "facets", Tr("Flat pieces:"), Unit::Count, 6, 1, 24)->setToolTip(Tr("In a quarter of a round end"));
    auto* gap = Positive(param::kGap, "gap", Tr("Seam gap:"), 0.5);
    NewSheetFollowsRule({{gap, document::kSheetGap}});
    Check(param::kFlipped, "flipped", Tr("Put the sheet around the sketches"));
    OnChange([this, first, gap, isOpen]() { panel_.SetShown(gap, !isOpen(first->currentData().toString()).value_or(false)); });
}

} // namespace spark3d::ui::desktop
