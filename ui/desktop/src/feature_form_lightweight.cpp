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

void FeatureForm::Lattice() {
    using Spread = meshedit::LatticeSpread;
    panel_.FitWidth();
    // The faces that stay open are the last ones of one list.
    std::vector<std::string> nearIds = start_.targetFaceIds;
    const auto openCount = std::min(static_cast<std::size_t>(std::max(0, Whole(param::kOpenFaces, 0))), nearIds.size());
    const std::vector<std::string> openIds(nearIds.end() - static_cast<std::ptrdiff_t>(openCount), nearIds.end());
    nearIds.resize(nearIds.size() - openCount);

    auto* body = TargetBody(Tr("Select the solid or closed mesh to fill"));
    auto* cell = Choice(param::kKind, "cell", Tr("Cells:"),
                        {Tr("Gyroid: one smooth wall"), Tr("Schwarz P: round openings to all sides"), Tr("Schwarz D: smooth walls that cross"),
                         Tr("Cross: rods along X, Y and Z"), Tr("X: rods from corner to corner"), Tr("Octet: rods in triangles, the stiffest"),
                         Tr("Diamonds: upright walls that cross"), Tr("Honeycomb: upright walls")},
                        static_cast<int>(meshedit::LatticeCell::Gyroid));
    AsIcons(cell, {"lattice-gyroid", "lattice-schwarz-p", "lattice-schwarz-d", "lattice-cross", "lattice-x", "lattice-octet",
                   "lattice-diamonds", "lattice-honeycomb"});
    Positive(param::kWidth, "cellSize", Tr("Cell size:"), 10.0);
    const double first = Value(param::kWidth, 10.0);
    auto* uneven = panel_.AddCheck(QStringLiteral("uneven"), Tr("Other sizes along Y and Z"),
                                   Value(param::kLength, first) != first || Value(param::kHeight, first) != first);
    auto* length = Positive(param::kLength, "cellY", Tr("Size along Y:"), first);
    auto* height = Positive(param::kHeight, "cellZ", Tr("Size along Z:"), first);
    auto* share = Number(param::kShare, "share", Tr("Share of material:"), Unit::Ratio, 0.3, 0.02, 0.95);
    share->setToolTip(Tr("How much of the space is material, from 0 to 1. A solid body is 1"));
    auto* spread = Choice(param::kSpread, "spread", Tr("Changes:"), {Tr("The same everywhere"), Tr("From one end to the other"), Tr("Near faces")},
                          static_cast<int>(Spread::Even));
    auto* nearby = Pick("nearFaces", Tr("At these faces:"), Tr("Select faces, or none for the whole surface"), {Kind::Face}, true, true);
    Fill(nearby, Kind::Face, start_.targetBodyId, nearIds);
    auto* share2 = Number(param::kShare2, "share2", Tr("Share at the end:"), Unit::Ratio, 0.6, 0.02, 0.95);
    auto* axis = Choice(param::kAxis2, "axis", Tr("Along:"), {Tr("X"), Tr("Y"), Tr("Z")}, static_cast<int>(document::StandardAxis::Z));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The other way"));
    auto* blend = Positive(param::kDistance, "blend", Tr("Over a depth of:"), 10.0);
    auto* skin = Length(param::kThickness, "skin", Tr("Closed skin (0 is none):"), 0.0, 0.0);
    auto* open = Pick("openFaces", Tr("Open faces:"), Tr("Select the faces without a skin"), {Kind::Face}, true, true);
    Fill(open, Kind::Face, start_.targetBodyId, openIds);
    auto* place = panel_.AddCheck(QStringLiteral("place"), Tr("Move or turn the cells"),
                                  Value(param::kOffsetU, 0.0) != 0.0 || Value(param::kOffsetV, 0.0) != 0.0 ||
                                      Value(param::kOffset, 0.0) != 0.0 || Value(param::kTurnDeg, 0.0) != 0.0);
    auto* x = Length(param::kOffsetU, "moveX", Tr("Move along X:"), 0.0);
    auto* y = Length(param::kOffsetV, "moveY", Tr("Move along Y:"), 0.0);
    auto* z = Length(param::kOffset, "moveZ", Tr("Move along Z:"), 0.0);
    auto* turnAxis = Choice(param::kAxis, "turnAxis", Tr("Turn around:"), {Tr("X"), Tr("Y"), Tr("Z")},
                            static_cast<int>(document::StandardAxis::Z));
    auto* turn = Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 0.0);
    auto* detail = Number(param::kDetail, "detail", Tr("Detail:"), Unit::Ratio, 0.5, 0.0, 1.0);
    detail->setToolTip(Tr("From 0 for a rough mesh to 1 for a fine one, which takes longer"));
    // A rough mesh is there soon.
    slowPreviewMs_ = 8000;
    forPreview_ = [](FeatureNode& f) { f.parameters[param::kDetail] = -1.0; };
    auto* note = panel_.AddNote(QStringLiteral("thickness"));

    OnRead([=](FeatureNode& f) {
        const auto drop = [&f](std::initializer_list<const char*> names) {
            for (const char* name : names) {
                f.parameters.erase(name);
                f.formulas.erase(name);
            }
        };
        if (!uneven->isChecked()) {
            drop({param::kLength, param::kHeight});
        }
        if (!place->isChecked()) {
            drop({param::kOffsetU, param::kOffsetV, param::kOffset, param::kAxis, param::kTurnDeg});
        }
        f.targetFaceIds = nearby->shown ? nearby->Ids(Kind::Face) : std::vector<std::string>();
        const auto without = open->shown ? open->Ids(Kind::Face) : std::vector<std::string>();
        f.targetFaceIds.insert(f.targetFaceIds.end(), without.begin(), without.end());
        f.parameters[param::kOpenFaces] = static_cast<double>(without.size());
    });
    OnChange([=, this]() {
        const auto shape = workspace_.session_.GetBodyShape(body->BodyId());
        const bool isMesh = shape && kernel::IsMesh(shape.value);
        const auto change = static_cast<Spread>(spread->currentIndex());
        panel_.SetShown(length, uneven->isChecked());
        panel_.SetShown(height, uneven->isChecked());
        panel_.SetShown(nearby->button, change == Spread::NearFaces && !isMesh);
        panel_.SetShown(share2, change != Spread::Even);
        panel_.SetShown(axis, change == Spread::Along);
        panel_.SetShown(flipped, change == Spread::Along);
        panel_.SetShown(blend, change == Spread::NearFaces);
        panel_.SetShown(open->button, skin->value() > 0.0 && !isMesh);
        for (QWidget* input : std::initializer_list<QWidget*>{x, y, z, turnAxis, turn}) {
            panel_.SetShown(input, place->isChecked());
        }
        QString text;
        if (const auto lattice = document::LatticeOf(Read())) {
            const auto thick = [&](double part) {
                return viewport::LengthText(meshedit::ThicknessOf(lattice.value, part), panel_.Unit(), 2);
            };
            text = change == Spread::Even
                       ? Tr("The walls or rods are about %1 thick.").arg(thick(lattice.value.solidity))
                       : Tr("The walls or rods are about %1 to %2 thick.").arg(thick(lattice.value.solidity), thick(lattice.value.endSolidity));
            if (lattice.value.skin > 0.0 && (isMesh || open->items.empty())) {
                text += QLatin1Char(' ') + Tr("The skin is closed, so powder or resin of a 3D printer stays inside. Open a face, or add holes first.");
            }
        }
        note->setText(text);
    });
    problemOfInputs_ = [=, this]() {
        for (const auto* field : {nearby, open}) {
            if (field->shown && std::any_of(field->items.begin(), field->items.end(), [&](const auto& item) { return item.bodyId != body->BodyId(); })) {
                return Tr("Select faces of the body that gets the lattice");
            }
        }
        return QString();
    };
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
