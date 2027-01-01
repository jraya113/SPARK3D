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

/// The questions of a curve between two others
class BridgeForm final : public QObject {
public:
    explicit BridgeForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    struct Side {
        PickField* edge = nullptr;
        QComboBox* from = nullptr;
        QComboBox* sketch = nullptr;
        ValueBox* at = nullptr;
        QComboBox* smoothness = nullptr;
        ValueBox* tension = nullptr;
        QCheckBox* turned = nullptr;
    };

    std::string UsedAt(std::size_t i);
    Side AskSide(bool first);
    static std::string IdOf(const Side& side);
    std::optional<kernel::Shape> LineOf(const Side& side);
    void OnInput();
    void ReadBridge(FeatureNode& f);

    FeatureForm& form_;
    const std::vector<std::string>* used_ = nullptr;
    Side one_;
    Side two_;
    std::shared_ptr<std::string> known_;
};

void BridgeForm::Run() {
    used_ = &form_.start_.referenceFeatureIds;
    one_ = AskSide(true);
    two_ = AskSide(false);
    form_.FillTwoEdges(one_.edge, two_.edge);
    if (form_.IsNew() && one_.sketch->count() > 1) {
        one_.sketch->setCurrentIndex(one_.sketch->count() - 2);
        two_.sketch->setCurrentIndex(two_.sketch->count() - 1);
    }

    // A new choice of lines starts with the two ends that are nearest to each other.
    known_ = std::make_shared<std::string>(form_.IsNew() ? std::string() : IdOf(one_) + "/" + IdOf(two_));
    form_.OnChange([this] { OnInput(); });
    form_.OnRead([this](FeatureNode& f) { ReadBridge(f); });
}

std::string BridgeForm::UsedAt(std::size_t i) {
    return i < used_->size() ? (*used_)[i] : std::string();
}

BridgeForm::Side BridgeForm::AskSide(bool first) {
    Side side;
    const auto name = [first](const char* text) { return QString::fromLatin1(text) + (first ? QString() : QStringLiteral("2")); };
    const std::string sketch = UsedAt(first ? 0 : 1);
    form_.panel_.SetSection(ParameterDialog::Section::Input);
    side.from = form_.panel_.AddChoice(name("from"), first ? form_.Tr("From:") : form_.Tr("To:"), {form_.Tr("An edge"), form_.Tr("A sketch")});
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    side.edge = form_.Pick(first ? "edge" : "edge2", first ? form_.Tr("First edge:") : form_.Tr("Second edge:"),
                           form_.Tr("Select an edge near the end that the curve should meet"), {FeatureForm::Kind::Edge});
    form_.Fill(side.edge, FeatureForm::Kind::Edge, first ? form_.start_.targetBodyId : form_.start_.toolBodyId,
               first ? form_.start_.targetEdgeIds : form_.start_.toolEdgeIds);
    side.sketch =
        form_.SketchChoice(first ? "sketch1" : "sketch2", first ? form_.Tr("First sketch:") : form_.Tr("Second sketch:"),
                           FeatureForm::Shape::Lines, sketch, true);
    const bool noBodies = form_.IsNew() && form_.workspace_.session_.ListBodies().empty();
    side.from->setCurrentIndex(!sketch.empty() || noBodies ? 1 : 0);
    side.at = form_.Number(first ? param::kAtPercent : param::kAtPercent2, first ? "at" : "at2",
                           first ? form_.Tr("Leaves at (%):") : form_.Tr("Arrives at (%):"), FeatureForm::Unit::Ratio,
                           first ? 100.0 : 0.0, 0.0, 100.0);
    side.at->setToolTip(form_.Tr("0 is one end of the line, and 100 the other end"));
    side.smoothness = form_.SmoothnessInput(first ? param::kSmoothness : param::kSmoothness2, first ? "smoothness" : "smoothness2",
                                            first ? form_.Tr("Leaves:") : form_.Tr("Arrives:"));
    side.tension = form_.Number(first ? param::kTension : param::kTension2, first ? "tension" : "tension2",
                                first ? form_.Tr("First tension:") : form_.Tr("Second tension:"), FeatureForm::Unit::Ratio, 1.0, 0.05, 5.0);
    side.turned = form_.Check(first ? param::kOtherSide : param::kOtherSide2, first ? "turned" : "turned2",
                              first ? form_.Tr("Leave the other way") : form_.Tr("Arrive from the other way"));
    return side;
}

std::string BridgeForm::IdOf(const Side& side) {
    return side.from->currentIndex() == 1 ? side.sketch->currentData().toString().toStdString()
           : side.edge->items.empty()     ? std::string()
                                          : side.edge->BodyId() + "|" + side.edge->FirstId();
}

std::optional<kernel::Shape> BridgeForm::LineOf(const Side& side) {
    auto& session = form_.workspace_.session_;
    if (side.from->currentIndex() == 0) {
        const auto body = session.GetBodyShape(side.edge->BodyId());
        const auto index = session.ResolveEdgeIndex(side.edge->BodyId(), side.edge->FirstId());
        const auto line = body && index ? kernel::EdgeAsLine(body.value, *index) : kernel::Result<kernel::Shape>::Failure({});
        return line ? std::optional(line.value) : std::nullopt;
    }
    const auto sketch = session.GetFeature(side.sketch->currentData().toString().toStdString());
    const auto line = sketch ? document::PathOf(*sketch) : kernel::Result<kernel::Shape>::Failure({});
    return line ? std::optional(line.value) : std::nullopt;
}

void BridgeForm::OnInput() {
    const std::string now = IdOf(one_) + "/" + IdOf(two_);
    if (now != *known_ && !IdOf(one_).empty() && !IdOf(two_).empty()) {
        *known_ = now;
        const auto a = LineOf(one_);
        const auto b = LineOf(two_);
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
        one_.at->setValue(100.0 * best.first);
        two_.at->setValue(100.0 * best.second);
    }
    for (const auto& side : {one_, two_}) {
        form_.panel_.SetShown(side.edge->button, side.from->currentIndex() == 0);
        form_.panel_.SetShown(side.sketch, side.from->currentIndex() == 1);
        form_.panel_.SetShown(side.tension, side.smoothness->currentIndex() > 0);
        form_.panel_.SetShown(side.turned, side.smoothness->currentIndex() > 0);
    }
}

void BridgeForm::ReadBridge(FeatureNode& f) {
    const auto read = [&](const Side& side, std::string& body, std::vector<std::string>& edges) {
        const bool isEdge = side.from->currentIndex() == 0;
        body = isEdge ? side.edge->BodyId() : std::string();
        edges = isEdge ? side.edge->Ids(FeatureForm::Kind::Edge) : std::vector<std::string>();
        return isEdge ? std::string() : side.sketch->currentData().toString().toStdString();
    };
    const auto first = read(one_, f.targetBodyId, f.targetEdgeIds);
    const auto second = read(two_, f.toolBodyId, f.toolEdgeIds);
    f.referenceFeatureIds.clear();
    if (!first.empty() || !second.empty()) {
        f.referenceFeatureIds = {first, second};
    }
}

void FeatureForm::BridgeInputs() {
    (new BridgeForm(*this))->Run();
}

} // namespace spark3d::ui::desktop
