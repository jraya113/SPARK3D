// The panels of the surface commands. See feature_form.hpp.
#include "feature_form.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

std::vector<std::string> FeatureForm::SurfaceBodies() const {
    std::vector<std::string> ids;
    for (const auto& body : workspace_.session_.ListBodies()) {
        if (workspace_.session_.ValidateBody(body.id).solidCount == 0) {
            ids.push_back(body.id);
        }
    }
    return ids;
}

PickField* FeatureForm::ToolBody(const char* name, const QString& label, const QString& request) {
    auto* body = Pick(name, label, request, {Kind::Body});
    if (start_.toolFaceId.empty() && !start_.toolBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.toolBodyId});
    }
    OnRead([body](FeatureNode& f) {
        if (body->shown) {
            f.toolBodyId = body->BodyId();
        }
    });
    return body;
}

PickField* FeatureForm::SurfaceFaces(const QString& request) {
    // A surface that was selected as a whole stands for all of its faces.
    const auto surfaces = SurfaceBodies();
    const std::string whole = offered_.kind == Kind::Body && std::ranges::count(surfaces, offered_.bodyId) != 0
                                  ? offered_.bodyId
                                  : std::string();
    auto* faces = Pick("faces", Tr("Faces:"), request, {Kind::Face}, true);
    if (!whole.empty()) {
        std::vector<std::string> ids;
        for (const auto& face : workspace_.session_.ListFaces(whole)) {
            ids.push_back(face.id);
        }
        Fill(faces, Kind::Face, whole, ids);
        offered_ = {};
    }
    auto ids = start_.targetFaceIds;
    if (!start_.targetFaceId.empty()) {
        ids.push_back(start_.targetFaceId); // Older documents name a single face here.
    }
    Fill(faces, Kind::Face, start_.targetBodyId, ids);
    OnRead([faces](FeatureNode& f) {
        f.targetBodyId = faces->BodyId();
        f.targetFaceId.clear();
        f.targetFaceIds = faces->Ids(Kind::Face);
    });
    return faces;
}

PickField* FeatureForm::SurfaceEdges(const QString& request) {
    auto* edges = Pick("edges", Tr("Edges:"), request, {Kind::Edge}, true);
    Fill(edges, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    OnRead([edges](FeatureNode& f) {
        f.targetBodyId = edges->BodyId();
        f.targetEdgeIds = edges->Ids(Kind::Edge);
    });
    return edges;
}

void FeatureForm::Patch() {
    auto* line = panel_.AddChoice(QStringLiteral("line"), Tr("Fill:"), {Tr("Edges or a face of a body")});
    for (const auto& f : workspace_.session_.ListFeatures()) {
        const bool isClosed = f.type == FeatureType::Sketch3D ? !f.curves.IsNull() : f.sketch && document::IsClosedProfile(*f.sketch);
        if (isClosed && document::IsActive(f)) {
            line->addItem(QString::fromStdString(f.name.empty() ? f.id : f.name), QString::fromStdString(f.id));
        }
    }
    if (!start_.referenceFeatureId.empty()) {
        line->setCurrentIndex(std::max(0, line->findData(QString::fromStdString(start_.referenceFeatureId))));
    } else if (IsNew() && workspace_.session_.ListBodies().empty()) {
        line->setCurrentIndex(line->count() - 1);
    }
    auto* outline = Pick("edges", Tr("Outline:"), Tr("Select edges that form a closed loop, or a face"),
                         {Kind::Edge, Kind::Face}, true);
    Fill(outline, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    if (!start_.targetFaceId.empty()) {
        Fill(outline, Kind::Face, start_.targetBodyId, {start_.targetFaceId});
    }
    auto* smooth = Check(param::kTangent, "tangent", Tr("Go on smoothly from the faces around it"));
    OnChange([=, this]() {
        panel_.SetShown(line, line->count() > 1);
        panel_.SetShown(outline->button, line->currentIndex() == 0);
        panel_.SetShown(smooth, line->currentIndex() == 0 && !outline->Ids(Kind::Edge).empty());
    });
    OnRead([line, outline](FeatureNode& f) {
        f.referenceFeatureId = line->currentData().toString().toStdString();
        if (line->currentIndex() > 0) {
            f.targetBodyId.clear();
            f.targetEdgeIds.clear();
            f.targetFaceId.clear();
            f.parameters.erase(param::kTangent);
            return;
        }
        const auto faces = outline->Ids(Kind::Face);
        f.targetBodyId = outline->BodyId();
        f.targetEdgeIds = outline->Ids(Kind::Edge);
        f.targetFaceId = f.targetEdgeIds.empty() && !faces.empty() ? faces.front() : std::string();
        if (f.targetEdgeIds.empty()) {
            f.parameters.erase(param::kTangent);
        }
    });
}

void FeatureForm::Stitch() {
    auto* bodies = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Surfaces:"),
                                       {nullptr, Tr("Select two or more surfaces"), {Kind::Body}, true, true, false, true, {}});
    if (!IsNew()) {
        Fill(bodies, Kind::Body, {}, start_.toolBodyIds);
    } else if (const auto surfaces = SurfaceBodies(); surfaces.size() > 1) {
        // The selected ones, or all of them
        std::vector<std::string> chosen;
        for (const auto& item : offeredItems_) {
            if (item.kind == Kind::Body && std::ranges::count(surfaces, item.bodyId) != 0) {
                chosen.push_back(item.bodyId);
            }
        }
        Fill(bodies, Kind::Body, {}, chosen.size() > 1 ? chosen : surfaces);
    }
    OnRead([bodies](FeatureNode& f) { f.toolBodyIds = bodies->Ids(Kind::Body); });
}

void FeatureForm::Thicken() {
    SurfaceFaces(Tr("Select one or more faces that touch"));
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.5);
    auto* middle = Check(param::kSymmetric, "symmetric", Tr("Half on either side"));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("To the other side"));
    OnChange([=, this]() { panel_.SetShown(flipped, !middle->isChecked()); });
}

void FeatureForm::OffsetSurfaces() {
    SurfaceFaces(Tr("Select one or more faces that touch"));
    Length(param::kDistance, "distance", Tr("Distance:"), 5.0)
        ->setToolTip(Tr("Negative goes to the other side. 0 copies the faces"));
}

void FeatureForm::ExtendSurfaceEdges() {
    SurfaceEdges(Tr("Select open edges of a surface"));
    Positive(param::kDistance, "distance", Tr("Distance:"), 5.0);
}

void FeatureForm::Ruled() {
    SurfaceEdges(Tr("Select one or more edges"));
    auto* kind = Choice(param::kKind, "kind", Tr("Direction:"),
                        {Tr("At a right angle to the face"), Tr("Straight on from the face"), Tr("Along an axis")}, 0);
    auto* axis = AxisInputs("axis", Tr("Axis:"), false);
    Positive(param::kLength, "length", Tr("Length:"), 10.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Tilt:"), 0.0, -180.0, 180.0);
    auto* other = Check(param::kOtherSide, "otherFace", Tr("Measure from the other face at the edge"));
    Check(param::kFlipped, "flipped", Tr("To the other side"));
    OnChange([=, this]() {
        const bool alongAxis = kind->currentIndex() == static_cast<int>(document::RuledKind::AlongAxis);
        panel_.SetShown(axis, alongAxis);
        panel_.SetShown(angle, !alongAxis);
        panel_.SetShown(other, !alongAxis);
    });
}

void FeatureForm::Trim() {
    auto* surface = TargetBody(Tr("Select the surface to trim"));
    const auto surfaces = SurfaceBodies();
    if (surface->items.empty() && surfaces.size() == 1) {
        Fill(surface, Kind::Body, {}, surfaces);
    }
    auto* tool = PlaneInputs(Tr("Cut with:"), 2, true);
    tool->addItem(Tr("Another body"));
    const int byBody = tool->count() - 1;
    auto* body = ToolBody("toolBody", Tr("Cutting body:"), Tr("Select the body that crosses the surface"));
    const auto bodies = workspace_.session_.ListBodies();
    if (!body->items.empty() || (IsNew() && bodies.size() > 1)) {
        tool->setCurrentIndex(byBody);
    }
    if (IsNew() && bodies.size() == 2 && !surface->items.empty()) {
        Fill(body, Kind::Body, {}, {bodies[bodies.front().id == surface->BodyId() ? 1 : 0].id});
    }
    OnChange([=, this]() { panel_.SetShown(body->button, tool->currentIndex() == byBody); });
    Check(param::kFlipped, "flipped", Tr("Keep the other part"));
}

void FeatureForm::ReplaceFaces() {
    TargetFace(Tr("Select a flat face of a solid"));
    auto* surface = ToolBody("toolBody", Tr("Surface:"), Tr("Select the surface that shapes the new face"));
    if (const auto surfaces = SurfaceBodies(); surface->items.empty() && surfaces.size() == 1) {
        Fill(surface, Kind::Body, {}, surfaces);
    }
}

} // namespace spark3d::ui::desktop
