// The panels for lattices, patterns over a face and shapes between faces.
#include "feature_form.hpp"
#include "spark3d/connect/connect_faces.hpp"
#include "spark3d/document/lightweight.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLocale>
#include <QToolButton>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

/// The questions of a Lattice
class LatticeForm final : public QObject {
public:
    explicit LatticeForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    using Spread = meshedit::LatticeSpread;

    void AskSizes();
    void ReadLattice(FeatureNode& f);
    void OnInput();

    FeatureForm& form_;
    std::vector<std::string> nearIds_;
    std::vector<std::string> openIds_;
    PickField* body_ = nullptr;
    QCheckBox* uneven_ = nullptr;
    ValueBox* length_ = nullptr;
    ValueBox* height_ = nullptr;
    QComboBox* spread_ = nullptr;
    PickField* nearby_ = nullptr;
    ValueBox* share2_ = nullptr;
    QComboBox* axis_ = nullptr;
    QCheckBox* flipped_ = nullptr;
    ValueBox* blend_ = nullptr;
    ValueBox* skin_ = nullptr;
    PickField* open_ = nullptr;
    QCheckBox* place_ = nullptr;
    ValueBox* x_ = nullptr;
    ValueBox* y_ = nullptr;
    ValueBox* z_ = nullptr;
    QComboBox* turnAxis_ = nullptr;
    ValueBox* turn_ = nullptr;
    QLabel* note_ = nullptr;
};

void LatticeForm::Run() {
    form_.panel_.FitWidth();
    // The faces that stay open are the last ones of one list.
    nearIds_ = form_.start_.targetFaceIds;
    const auto openCount = std::min(static_cast<std::size_t>(std::max(0, form_.Whole(param::kOpenFaces, 0))), nearIds_.size());
    openIds_ = std::vector<std::string>(nearIds_.end() - static_cast<std::ptrdiff_t>(openCount), nearIds_.end());
    nearIds_.resize(nearIds_.size() - openCount);

    AskSizes();
    // A rough mesh is there soon.
    form_.slowPreviewMs_ = 8000;
    form_.forPreview_ = [](FeatureNode& f) { f.parameters[param::kDetail] = -1.0; };
    note_ = form_.panel_.AddNote(QStringLiteral("thickness"));

    form_.OnRead([this](FeatureNode& f) { ReadLattice(f); });
    form_.OnChange([this] { OnInput(); });
    form_.problemOfInputs_ = [this]() {
        for (const auto* field : {nearby_, open_}) {
            if (field->shown && std::any_of(field->items.begin(), field->items.end(),
                                            [&](const auto& item) { return item.bodyId != body_->BodyId(); })) {
                return form_.Tr("Select faces of the body that gets the lattice");
            }
        }
        return QString();
    };
}

void LatticeForm::AskSizes() {
    body_ = form_.TargetBody(form_.Tr("Select the solid or closed mesh to fill"));
    auto* cell = form_.Choice(param::kKind, "cell", form_.Tr("Cells:"),
                              {form_.Tr("Gyroid: one smooth wall"), form_.Tr("Schwarz P: round openings to all sides"),
                               form_.Tr("Schwarz D: smooth walls that cross"), form_.Tr("Cross: rods along X, Y and Z"),
                               form_.Tr("X: rods from corner to corner"), form_.Tr("Octet: rods in triangles, the stiffest"),
                               form_.Tr("Diamonds: upright walls that cross"), form_.Tr("Honeycomb: upright walls")},
                              static_cast<int>(meshedit::LatticeCell::Gyroid));
    form_.AsIcons(cell, {"lattice-gyroid", "lattice-schwarz-p", "lattice-schwarz-d", "lattice-cross", "lattice-x", "lattice-octet",
                         "lattice-diamonds", "lattice-honeycomb"});
    form_.Positive(param::kWidth, "cellSize", form_.Tr("Cell size:"), 10.0);
    const double first = form_.Value(param::kWidth, 10.0);
    uneven_ = form_.panel_.AddCheck(QStringLiteral("uneven"), form_.Tr("Other sizes along Y and Z"),
                                    form_.Value(param::kLength, first) != first || form_.Value(param::kHeight, first) != first);
    length_ = form_.Positive(param::kLength, "cellY", form_.Tr("Size along Y:"), first);
    height_ = form_.Positive(param::kHeight, "cellZ", form_.Tr("Size along Z:"), first);
    auto* share = form_.Number(param::kShare, "share", form_.Tr("Share of material:"), FeatureForm::Unit::Ratio, 0.3, 0.02, 0.95);
    share->setToolTip(form_.Tr("How much of the space is material, from 0 to 1. A solid body is 1"));
    spread_ = form_.Choice(param::kSpread, "spread", form_.Tr("Changes:"),
                           {form_.Tr("The same everywhere"), form_.Tr("From one end to the other"), form_.Tr("Near faces")},
                           static_cast<int>(Spread::Even));
    nearby_ = form_.Pick("nearFaces", form_.Tr("At these faces:"), form_.Tr("Select faces, or none for the whole surface"),
                         {FeatureForm::Kind::Face}, true, true);
    form_.Fill(nearby_, FeatureForm::Kind::Face, form_.start_.targetBodyId, nearIds_);
    share2_ = form_.Number(param::kShare2, "share2", form_.Tr("Share at the end:"), FeatureForm::Unit::Ratio, 0.6, 0.02, 0.95);
    axis_ = form_.Choice(param::kAxis2, "axis", form_.Tr("Along:"), {form_.Tr("X"), form_.Tr("Y"), form_.Tr("Z")},
                         static_cast<int>(document::StandardAxis::Z));
    flipped_ = form_.Check(param::kFlipped, "flipped", form_.Tr("The other way"));
    blend_ = form_.Positive(param::kDistance, "blend", form_.Tr("Over a depth of:"), 10.0);
    skin_ = form_.Length(param::kThickness, "skin", form_.Tr("Closed skin (0 is none):"), 0.0, 0.0);
    open_ = form_.Pick("openFaces", form_.Tr("Open faces:"), form_.Tr("Select the faces without a skin"), {FeatureForm::Kind::Face}, true, true);
    form_.Fill(open_, FeatureForm::Kind::Face, form_.start_.targetBodyId, openIds_);
    place_ = form_.panel_.AddCheck(QStringLiteral("place"), form_.Tr("Move or turn the cells"),
                                   form_.Value(param::kOffsetU, 0.0) != 0.0 || form_.Value(param::kOffsetV, 0.0) != 0.0 ||
                                       form_.Value(param::kOffset, 0.0) != 0.0 || form_.Value(param::kTurnDeg, 0.0) != 0.0);
    x_ = form_.Length(param::kOffsetU, "moveX", form_.Tr("Move along X:"), 0.0);
    y_ = form_.Length(param::kOffsetV, "moveY", form_.Tr("Move along Y:"), 0.0);
    z_ = form_.Length(param::kOffset, "moveZ", form_.Tr("Move along Z:"), 0.0);
    turnAxis_ = form_.Choice(param::kAxis, "turnAxis", form_.Tr("Turn around:"), {form_.Tr("X"), form_.Tr("Y"), form_.Tr("Z")},
                             static_cast<int>(document::StandardAxis::Z));
    turn_ = form_.Angle(param::kTurnDeg, "turn", form_.Tr("Turn by:"), 0.0);
    auto* detail = form_.Number(param::kDetail, "detail", form_.Tr("Detail:"), FeatureForm::Unit::Ratio, 0.5, 0.0, 1.0);
    detail->setToolTip(form_.Tr("From 0 for a rough mesh to 1 for a fine one, which takes longer"));
}

void LatticeForm::ReadLattice(FeatureNode& f) {
    const auto drop = [&f](std::initializer_list<const char*> names) {
        for (const char* name : names) {
            f.parameters.erase(name);
            f.formulas.erase(name);
        }
    };
    if (!uneven_->isChecked()) {
        drop({param::kLength, param::kHeight});
    }
    if (!place_->isChecked()) {
        drop({param::kOffsetU, param::kOffsetV, param::kOffset, param::kAxis, param::kTurnDeg});
    }
    f.targetFaceIds = nearby_->shown ? nearby_->Ids(FeatureForm::Kind::Face) : std::vector<std::string>();
    const auto without = open_->shown ? open_->Ids(FeatureForm::Kind::Face) : std::vector<std::string>();
    f.targetFaceIds.insert(f.targetFaceIds.end(), without.begin(), without.end());
    f.parameters[param::kOpenFaces] = static_cast<double>(without.size());
}

void LatticeForm::OnInput() {
    const auto shape = form_.workspace_.session_.GetBodyShape(body_->BodyId());
    const bool isMesh = shape && kernel::IsMesh(shape.value);
    const auto change = static_cast<Spread>(spread_->currentIndex());
    form_.panel_.SetShown(length_, uneven_->isChecked());
    form_.panel_.SetShown(height_, uneven_->isChecked());
    form_.panel_.SetShown(nearby_->button, change == Spread::NearFaces && !isMesh);
    form_.panel_.SetShown(share2_, change != Spread::Even);
    form_.panel_.SetShown(axis_, change == Spread::Along);
    form_.panel_.SetShown(flipped_, change == Spread::Along);
    form_.panel_.SetShown(blend_, change == Spread::NearFaces);
    form_.panel_.SetShown(open_->button, skin_->value() > 0.0 && !isMesh);
    for (QWidget* input : std::initializer_list<QWidget*>{x_, y_, z_, turnAxis_, turn_}) {
        form_.panel_.SetShown(input, place_->isChecked());
    }
    QString text;
    if (const auto lattice = document::LatticeOf(form_.Read())) {
        const auto thick = [&](double part) {
            return viewport::LengthText(meshedit::ThicknessOf(lattice.value, part), form_.panel_.Unit(), 2);
        };
        text = change == Spread::Even
                   ? form_.Tr("The walls or rods are about %1 thick.").arg(thick(lattice.value.solidity))
                   : form_.Tr("The walls or rods are about %1 to %2 thick.").arg(thick(lattice.value.solidity), thick(lattice.value.endSolidity));
        if (lattice.value.skin > 0.0 && (isMesh || open_->items.empty())) {
            text +=
                QLatin1Char(' ') +
                form_.Tr("The skin is closed, so powder or resin of a 3D printer stays inside. Open a face, or add holes first.");
        }
    }
    note_->setText(text);
}

void FeatureForm::Lattice() {
    (new LatticeForm(*this))->Run();
}

void FeatureForm::FacePattern() {
    using Layout = kernel::PatternLayout;
    panel_.FitWidth();
    auto* face = TargetFace(Tr("Select a flat or curved face"));
    auto* object = Choice(param::kKind, "object", Tr("Objects:"), {Tr("Domes"), Tr("Cylinders"), Tr("Boxes"), Tr("Hexagons"), Tr("Cones")},
                          static_cast<int>(kernel::PatternObject::Cylinder));
    AsIcons(object, {"object-dome", "object-cylinder", "object-box", "object-hexagon", "object-cone"});
    auto* result = Choice(param::kMakes, "result", Tr("Result:"), {Tr("Raise from the face"), Tr("Cut into the body"), Tr("New body of the objects")},
                          static_cast<int>(kernel::PatternResult::Cut));
    AsIcons(result, {"union", "subtract", "output-new-solid"});
    auto* layout = Choice(param::kPattern, "layout", Tr("Layout:"),
                          {Tr("Rows and columns"), Tr("Triangles"), Tr("Honeycomb"), Tr("Rings"), Tr("Spokes")}, static_cast<int>(Layout::Triangular));
    AsIcons(layout, {"layout-rows", "layout-triangles", "layout-honeycomb", "layout-rings", "layout-spokes"});
    Positive(param::kSpacing, "spacing", Tr("Spacing:"), 5.0);
    auto* rowGap = Length(param::kRowGap, "rowGap", Tr("Between rows (0 is the same):"), 0.0, 0.0);
    auto* spokes = Count(param::kCount, "spokes", Tr("Spokes:"), 12);
    spokes->setRange(1, 360);
    Positive(param::kDiameter, "startSize", Tr("Size at the start:"), 2.0);
    Positive(param::kDiameterEnd, "endSize", Tr("Size at the end:"), 4.0);
    Choice(param::kGrowth, "growth", Tr("Size changes:"), {Tr("Along the rows"), Tr("From row to row"), Tr("From the middle outwards")},
           static_cast<int>(kernel::PatternGrowth::Across));
    auto* late = Number(param::kSpread, "late", Tr("Change comes late:"), Unit::Ratio, 1.0, 0.1, 10.0);
    late->setToolTip(Tr("1 changes the size evenly. More changes it near the end, less near the start"));
    auto* through = panel_.AddCheck(QStringLiteral("throughAll"), Tr("Through the whole body"), Value(param::kDepth, 1.0) == 0.0);
    const double stored = Value(param::kDepth, 1.0);
    auto* depth = panel_.AddLength(QStringLiteral("depth"), Tr("Height or depth:"), stored > 0.0 ? stored : 1.0, 0.001, kReach);
    if (const auto formula = start_.formulas.find(param::kDepth); formula != start_.formulas.end()) {
        depth->SetFormula(QString::fromStdString(formula->second));
    }
    Length(param::kMargin, "margin", Tr("Free along the border:"), 1.0, 0.0);
    Check(param::kCutObjects, "cutObjects", Tr("Also objects that the border cuts"));
    auto* parallel = Check(param::kParallel, "parallel", Tr("All point the same way"));
    parallel->setToolTip(Tr("Otherwise each one points straight out of a curved face"));
    Angle(param::kAngleDeg, "turn", Tr("Turn the pattern:"), 0.0);
    Length(param::kOffsetU, "moveU", Tr("Move across:"), 0.0);
    Length(param::kOffsetV, "moveV", Tr("Move up:"), 0.0);
    auto* note = panel_.AddNote(QStringLiteral("number"));

    const auto goesThrough = [=]() {
        return result->currentIndex() == static_cast<int>(kernel::PatternResult::Cut) && object->currentIndex() != static_cast<int>(kernel::PatternObject::Dome) &&
               through->isChecked();
    };
    OnRead([=](FeatureNode& f) {
        f.formulas.erase(param::kDepth);
        f.parameters[param::kDepth] = goesThrough() ? 0.0 : depth->value();
        if (!goesThrough() && !depth->Formula().isEmpty()) {
            f.formulas[param::kDepth] = depth->Formula().toStdString();
        }
    });
    OnChange([=, this]() {
        const auto kind = static_cast<Layout>(layout->currentIndex());
        panel_.SetShown(rowGap, kind == Layout::Rectangular || kind == Layout::Rings);
        panel_.SetShown(spokes, kind == Layout::Spokes);
        const bool isCut = result->currentIndex() == static_cast<int>(kernel::PatternResult::Cut);
        panel_.SetShown(through, isCut && object->currentIndex() != static_cast<int>(kernel::PatternObject::Dome));
        panel_.SetShown(depth, !goesThrough());
        const auto info = InfoOf(face);
        panel_.SetShown(parallel, info && info->surfaceType != kernel::FaceSurfaceType::Plane);
        QString text;
        const auto shape = workspace_.session_.GetBodyShape(face->BodyId());
        const auto index = workspace_.session_.ResolveFaceIndex(face->BodyId(), face->FirstId());
        if (const auto pattern = document::FacePatternOf(Read()); pattern && shape && index) {
            const auto spots = kernel::PlanFacePattern(shape.value, *index, pattern.value);
            text = spots ? Tr("Objects: %1").arg(spots.value.size()) : QString();
        }
        note->setText(text);
    });
    ArrowOnFace("depth", depth, face, [=]() {
        return goesThrough() ? 0.0 : result->currentIndex() == static_cast<int>(kernel::PatternResult::Cut) ? -1.0 : 1.0;
    });
}

void FeatureForm::ConnectFaces() {
    using Style = connect::ConnectStyle;
    slowPreviewMs_ = 20000; // The previews are there to be compared, so they are worth the wait.
    panel_.FitWidth();
    PickField ends;
    ends.request = Tr("Select two or more faces, flat ones or the outside of round parts");
    ends.kinds = {Kind::Face};
    ends.many = ends.manyBodies = ends.mixed = true;
    if (IsNew() && offered_.kind == Kind::Face) {
        std::copy_if(offeredItems_.begin(), offeredItems_.end(), std::back_inserter(ends.items),
                     [](const auto& item) { return item.kind == Kind::Face; });
        offered_ = {};
    }
    auto* faces = panel_.AddPickField(QStringLiteral("faces"), Tr("Faces to join:"), std::move(ends));
    for (const auto& id : start_.targetFaceIds) {
        Fill(faces, Kind::Face, document::BodyOfItem(id), {id});
    }
    PickField others;
    others.request = Tr("Select the bodies that the shape goes around");
    others.kinds = {Kind::Body};
    others.many = others.manyBodies = others.optional = true;
    auto* avoid = panel_.AddPickField(QStringLiteral("avoid"), Tr("Bodies to avoid:"), std::move(others));
    Fill(avoid, Kind::Body, {}, start_.toolBodyIds);
    auto* style = Choice(param::kKind, "style", Tr("Shape:"),
                         {Tr("Round arms that meet in the middle"), Tr("Flat arms, easy to mill"), Tr("Round arms from face to face"),
                          Tr("Arms with a plate between them"), Tr("Solid block"), Tr("Girder of rods")},
                         static_cast<int>(Style::SmoothArms));
    AsIcons(style, {"connect-arms", "connect-flat", "connect-chain", "connect-web", "connect-block", "connect-girder"});
    auto* amount = Number(param::kShare, "amount", Tr("Material:"), Unit::Ratio, 0.5, 0.0, 1.0);
    amount->setToolTip(Tr("From 0 for the least to 1 for the most"));
    auto* clearance = Length(param::kClearance, "clearance", Tr("Distance to those bodies:"), 2.0, 0.0);
    panel_.AddNote(QStringLiteral("strength"))
        ->setText(Tr("This only suggests a shape. It does not know the loads, so check the strength on the Simulate tab."));
    OnRead([=](FeatureNode& f) {
        f.targetFaceIds = faces->Ids(Kind::Face);
        f.toolBodyIds = avoid->Ids(Kind::Body);
    });
    OnChange([=, this]() {
        panel_.SetShown(amount, style->currentIndex() != static_cast<int>(Style::Block));
        panel_.SetShown(clearance, !avoid->items.empty());
    });
    problemOfInputs_ = [this, faces]() { return faces->items.size() < 2 ? Tr("Select two or more faces") : QString(); };
}

} // namespace spark3d::ui::desktop
