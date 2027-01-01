// The inputs of 3D sketches: lines drawn anywhere in space, helixes, lines laid on faces, and lines
// where shapes cross.
#include "feature_form.hpp"
#include "space_drawing.hpp"
#include "spark3d/kernel/bridge_curve.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::SpaceCurveKind;
using document::SpaceRule;
using document::SpaceSource;
using kernel::Vec3;
using viewport::ScreenPoint;

// --- The panels ---

void FeatureForm::SpaceSketchInputs() {
    switch (static_cast<SpaceSource>(Whole(param::kKind, 0))) {
    case SpaceSource::Drawn:
#ifdef SPARK3D_HAS_SKETCH
        drawing_ = std::make_shared<SpaceDrawing>(*this);
#else
        panel_.AddNote(QStringLiteral("noSketches"))->setText(Tr("This build cannot draw sketches."));
#endif
        break;
    case SpaceSource::Helix: HelixInputs(); break;
    case SpaceSource::Projected: ProjectedInputs(); break;
    case SpaceSource::Crossing: CrossingInputs(); break;
    case SpaceSource::Bridge: BridgeInputs(); break;
    }
}

void FeatureForm::HelixInputs() {
    using document::HelixBy;
    AxisInputs("axis", Tr("Around:"), true);
    Positive(param::kRadius, "radius", Tr("Radius at the start:"), 10.0);
    auto* by = Choice(param::kHelixBy, "helixBy", Tr("Given by:"), {Tr("Pitch and turns"), Tr("Pitch and height"), Tr("Turns and height")}, 0);
    auto* pitch = Length(param::kPitch, "pitch", Tr("Pitch:"), 5.0, 0.0);
    auto* turns = Number(param::kTurns, "turns", Tr("Turns:"), Unit::Ratio, 5.0, 0.01, 1000.0);
    auto* height = Length(param::kHeight, "height", Tr("Height:"), 25.0, 0.0);
    Angle(param::kTaperDeg, "taper", Tr("Taper:"), 0.0, -80.0, 80.0);
    Angle(param::kAngleDeg, "startAngle", Tr("Start angle:"), 0.0);
    Length(param::kOffset, "offset", Tr("Start offset:"), 0.0);
    Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    Check(param::kFlipped, "flipped", Tr("The other way along the axis"));
    OnChange([=, this]() {
        const auto how = static_cast<HelixBy>(by->currentIndex());
        panel_.SetShown(pitch, how != HelixBy::TurnsAndHeight);
        panel_.SetShown(turns, how != HelixBy::PitchAndHeight);
        panel_.SetShown(height, how != HelixBy::PitchAndTurns);
    });
}

std::vector<QWidget*> FeatureForm::BodyOrFaces(const QString& label) {
    auto* where = panel_.AddChoice(QStringLiteral("where"), label, {Tr("A whole body"), Tr("Chosen faces")});
    auto* faces = Pick("faces", Tr("Faces:"), Tr("Select faces of one body"), {Kind::Face}, true);
    Fill(faces, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    where->setCurrentIndex(faces->items.empty() ? 0 : 1);
    auto* body = TargetBody(Tr("Select a body"));
    OnChange([=, this]() {
        panel_.SetShown(faces->button, where->currentIndex() == 1);
        panel_.SetShown(body->button, where->currentIndex() == 0);
    });
    OnRead([faces](FeatureNode& f) {
        f.targetFaceIds.clear();
        if (faces->shown) {
            f.targetBodyId = faces->BodyId();
            f.targetFaceIds = faces->Ids(Kind::Face);
        }
    });
    return {where, faces->button, body->button};
}

void FeatureForm::ProjectedInputs() {
    const auto& used = start_.referenceFeatureIds;
    auto* source = SketchChoice("source", Tr("Sketch:"), Shape::Any, used.empty() ? std::string() : used.front(), true);
    BodyOrFaces(Tr("Onto:"));
    auto* how = Choice(param::kProjection, "projection", Tr("Each point goes:"), {Tr("In one direction"), Tr("The shortest way")}, 0);
    const bool hasOwn = start_.parameters.contains(param::kAxis) || !start_.referenceFeatureId.empty() || !start_.toolFaceId.empty();
    auto* own = panel_.AddCheck(QStringLiteral("ownDirection"), Tr("Choose the direction"), hasOwn);
    auto* axis = AxisInputs("direction", Tr("Direction:"), true);
    auto* axisFace = panel_.findChild<QToolButton*>(QStringLiteral("axisFace"));
    const auto needsAxis = [=, this]() {
        const auto f = workspace_.session_.GetFeature(source->currentData().toString().toStdString());
        const bool isFlat = !f || f->type == FeatureType::Sketch;
        return how->currentIndex() == 0 && (own->isChecked() || !isFlat);
    };
    OnChange([=, this]() {
        const auto f = workspace_.session_.GetFeature(source->currentData().toString().toStdString());
        panel_.SetShown(own, how->currentIndex() == 0 && (!f || f->type == FeatureType::Sketch));
        panel_.SetShown(axis, needsAxis());
        if (!needsAxis()) {
            panel_.SetShown(axisFace, false);
        }
    });
    OnRead([=](FeatureNode& f) {
        f.referenceFeatureIds = {source->currentData().toString().toStdString()};
        if (!needsAxis()) {
            f.referenceFeatureId.clear();
            f.toolBodyId.clear();
            f.toolFaceId.clear();
            f.parameters.erase(param::kAxis);
        }
    });
}

void FeatureForm::CrossingInputs() {
    using document::CrossingOf;
    const int wanted = IsNew() && workspace_.session_.ListBodies().empty() ? static_cast<int>(CrossingOf::TwoSketches) : 0;
    auto* of = Choice(param::kCrossing, "crossing", Tr("Crossing:"), {Tr("Body and plane"), Tr("Two bodies"), Tr("Two sketches")}, wanted);
    const auto first = BodyOrFaces(Tr("First:"));
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* planeFace = panel_.findChild<QToolButton*>(QStringLiteral("planeFace"));
    auto* offset = Length(param::kOffset, "offset", Tr("Offset:"), 0.0);
    auto* second = ToolBody("toolBody", Tr("Second body:"), Tr("Select the body that crosses the first one"));
    const auto& used = start_.referenceFeatureIds;
    auto* one = SketchChoice("sketch1", Tr("First sketch:"), Shape::Any, used.empty() ? std::string() : used[0]);
    auto* two = SketchChoice("sketch2", Tr("Second sketch:"), Shape::Any, used.size() < 2 ? std::string() : used[1]);
    if (IsNew() && one->count() > 1) {
        one->setCurrentIndex(one->count() - 2);
        two->setCurrentIndex(two->count() - 1);
    }
    OnChange([=, this]() {
        const auto now = static_cast<CrossingOf>(of->currentIndex());
        if (now == CrossingOf::TwoSketches) {
            for (auto* input : first) {
                panel_.SetShown(input, false);
            }
        } else {
            panel_.SetShown(first.front(), true);
        }
        panel_.SetShown(plane, now == CrossingOf::BodyAndPlane);
        panel_.SetShown(offset, now == CrossingOf::BodyAndPlane);
        if (now != CrossingOf::BodyAndPlane) {
            panel_.SetShown(planeFace, false);
        }
        panel_.SetShown(second->button, now == CrossingOf::TwoBodies);
        panel_.SetShown(one, now == CrossingOf::TwoSketches);
        panel_.SetShown(two, now == CrossingOf::TwoSketches);
    });
    OnRead([=](FeatureNode& f) {
        const auto now = static_cast<CrossingOf>(of->currentIndex());
        f.referenceFeatureIds.clear();
        if (now == CrossingOf::TwoSketches) {
            f.referenceFeatureIds = {one->currentData().toString().toStdString(), two->currentData().toString().toStdString()};
            f.targetBodyId.clear();
            f.targetFaceIds.clear();
        }
        if (now != CrossingOf::BodyAndPlane) {
            f.referenceFeatureId.clear();
            f.parameters.erase(param::kPlane);
            f.parameters.erase(param::kOffset);
            f.formulas.erase(param::kOffset);
        }
    });
}

void FeatureForm::BridgeInputs() {
    struct Side {
        PickField* edge = nullptr;
        QComboBox* from = nullptr;
        QComboBox* sketch = nullptr;
        ValueBox* at = nullptr;
        QComboBox* smoothness = nullptr;
        ValueBox* tension = nullptr;
        QCheckBox* turned = nullptr;
    };
    const auto& used = start_.referenceFeatureIds;
    const auto usedAt = [&](std::size_t i) { return i < used.size() ? used[i] : std::string(); };
    const auto make = [&](bool first) {
        Side side;
        const auto name = [first](const char* text) { return QString::fromLatin1(text) + (first ? QString() : QStringLiteral("2")); };
        const std::string sketch = usedAt(first ? 0 : 1);
        panel_.SetSection(ParameterDialog::Section::Input);
        side.from = panel_.AddChoice(name("from"), first ? Tr("From:") : Tr("To:"), {Tr("An edge"), Tr("A sketch")});
        panel_.SetSection(ParameterDialog::Section::Behavior);
        side.edge = Pick(first ? "edge" : "edge2", first ? Tr("First edge:") : Tr("Second edge:"), Tr("Select an edge near the end that the curve should meet"), {Kind::Edge});
        Fill(side.edge, Kind::Edge, first ? start_.targetBodyId : start_.toolBodyId, first ? start_.targetEdgeIds : start_.toolEdgeIds);
        side.sketch = SketchChoice(first ? "sketch1" : "sketch2", first ? Tr("First sketch:") : Tr("Second sketch:"), Shape::Lines, sketch, true);
        const bool noBodies = IsNew() && workspace_.session_.ListBodies().empty();
        side.from->setCurrentIndex(!sketch.empty() || noBodies ? 1 : 0);
        side.at = Number(first ? param::kAtPercent : param::kAtPercent2, first ? "at" : "at2", first ? Tr("Leaves at (%):") : Tr("Arrives at (%):"),
                         Unit::Ratio, first ? 100.0 : 0.0, 0.0, 100.0);
        side.at->setToolTip(Tr("0 is one end of the line, and 100 the other end"));
        side.smoothness = SmoothnessInput(first ? param::kSmoothness : param::kSmoothness2, first ? "smoothness" : "smoothness2",
                                          first ? Tr("Leaves:") : Tr("Arrives:"));
        side.tension = Number(first ? param::kTension : param::kTension2, first ? "tension" : "tension2",
                              first ? Tr("First tension:") : Tr("Second tension:"), Unit::Ratio, 1.0, 0.05, 5.0);
        side.turned = Check(first ? param::kOtherSide : param::kOtherSide2, first ? "turned" : "turned2",
                            first ? Tr("Leave the other way") : Tr("Arrive from the other way"));
        return side;
    };
    const Side one = make(true);
    const Side two = make(false);
    FillTwoEdges(one.edge, two.edge);
    if (IsNew() && one.sketch->count() > 1) {
        one.sketch->setCurrentIndex(one.sketch->count() - 2);
        two.sketch->setCurrentIndex(two.sketch->count() - 1);
    }

    const auto idOf = [](const Side& side) {
        return side.from->currentIndex() == 1 ? side.sketch->currentData().toString().toStdString()
               : side.edge->items.empty()     ? std::string()
                                              : side.edge->BodyId() + "|" + side.edge->FirstId();
    };
    const auto lineOf = [this](const Side& side) -> std::optional<kernel::Shape> {
        auto& session = workspace_.session_;
        if (side.from->currentIndex() == 0) {
            const auto body = session.GetBodyShape(side.edge->BodyId());
            const auto index = session.ResolveEdgeIndex(side.edge->BodyId(), side.edge->FirstId());
            const auto line = body && index ? kernel::EdgeAsLine(body.value, *index) : kernel::Result<kernel::Shape>::Failure({});
            return line ? std::optional(line.value) : std::nullopt;
        }
        const auto sketch = session.GetFeature(side.sketch->currentData().toString().toStdString());
        const auto line = sketch ? document::PathOf(*sketch) : kernel::Result<kernel::Shape>::Failure({});
        return line ? std::optional(line.value) : std::nullopt;
    };
    // A new choice of lines starts with the two ends that are nearest to each other.
    auto known = std::make_shared<std::string>(IsNew() ? std::string() : idOf(one) + "/" + idOf(two));
    OnChange([=, this]() {
        const std::string now = idOf(one) + "/" + idOf(two);
        if (now != *known && !idOf(one).empty() && !idOf(two).empty()) {
            *known = now;
            const auto a = lineOf(one);
            const auto b = lineOf(two);
            double least = std::numeric_limits<double>::max();
            std::pair best{1.0, 0.0};
            for (const double i : {1.0, 0.0}) {
                for (const double j : {0.0, 1.0}) {
                    const auto p = a ? kernel::PointOnLine(*a, i) : kernel::Result<Vec3>::Failure({});
                    const auto q = b ? kernel::PointOnLine(*b, j) : kernel::Result<Vec3>::Failure({});
                    if (const double d = p && q ? std::hypot(p.value.x - q.value.x, p.value.y - q.value.y, p.value.z - q.value.z) : least;
                        d < least - 1.0e-9) {
                        least = d;
                        best = {i, j};
                    }
                }
            }
            one.at->setValue(100.0 * best.first);
            two.at->setValue(100.0 * best.second);
        }
        for (const auto& side : {one, two}) {
            panel_.SetShown(side.edge->button, side.from->currentIndex() == 0);
            panel_.SetShown(side.sketch, side.from->currentIndex() == 1);
            panel_.SetShown(side.tension, side.smoothness->currentIndex() > 0);
            panel_.SetShown(side.turned, side.smoothness->currentIndex() > 0);
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto read = [&](const Side& side, std::string& body, std::vector<std::string>& edges) {
            const bool isEdge = side.from->currentIndex() == 0;
            body = isEdge ? side.edge->BodyId() : std::string();
            edges = isEdge ? side.edge->Ids(Kind::Edge) : std::vector<std::string>();
            return isEdge ? std::string() : side.sketch->currentData().toString().toStdString();
        };
        const auto first = read(one, f.targetBodyId, f.targetEdgeIds);
        const auto second = read(two, f.toolBodyId, f.toolEdgeIds);
        f.referenceFeatureIds.clear();
        if (!first.empty() || !second.empty()) {
            f.referenceFeatureIds = {first, second};
        }
    });
}

} // namespace spark3d::ui::desktop
