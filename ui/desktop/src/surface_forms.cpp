// The panels of the surface commands. See feature_form.hpp.
#include "feature_form.hpp"
#include "spark3d/document/scan_cover.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/surface_samples.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include "spark3d/kernel/surface_heal.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <tuple>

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

void FeatureForm::Heal() {
    auto* bodies = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Bodies:"),
                                       {nullptr, Tr("Select one or more bodies"), {Kind::Body}, true, true, false, true, {}});
    if (!IsNew()) {
        Fill(bodies, Kind::Body, {}, start_.toolBodyIds);
    } else {
        // The selected ones, or all surfaces
        std::vector<std::string> chosen;
        for (const auto& item : offeredItems_) {
            if (item.kind == Kind::Body) {
                chosen.push_back(item.bodyId);
            }
        }
        Fill(bodies, Kind::Body, {}, chosen.empty() ? SurfaceBodies() : chosen);
    }
    OnRead([bodies](FeatureNode& f) { f.toolBodyIds = bodies->Ids(Kind::Body); });
    Positive(param::kGap, "gap", Tr("Close gaps up to:"), 0.1)->setToolTip(Tr("Small gaps are closed before wider ones are tried"));
    auto* smallest = Length(param::kSmallest, "smallest", Tr("Remove details smaller than:"), 0.01, 0.0);
    smallest->setToolTip(Tr("Edges that are shorter and faces that are narrower go away. 0 keeps them"));
    Length(param::kHoleSize, "holeSize", Tr("Patch holes up to:"), 0.0, 0.0)
        ->setToolTip(Tr("The size across the hole. 0 leaves holes open"));
    Check(param::kMergeFaces, "mergeFaces", Tr("Join faces that go on into each other"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    struct Checked {
        std::vector<std::string> ids;
        double smallest = -1.0;
    };
    OnChange([=, this, checked = std::make_shared<Checked>()]() {
        const auto ids = bodies->Ids(Kind::Body);
        note->setVisible(!ids.empty());
        if (ids == checked->ids && smallest->value() == checked->smallest) {
            return;
        }
        *checked = {ids, smallest->value()};
        std::vector<kernel::Shape> shapes;
        for (const auto& id : ids) {
            if (const auto shape = workspace_.session_.GetBodyShape(id)) {
                shapes.push_back(shape.value);
            }
        }
        const auto faults = kernel::FindFaults(shapes, smallest->value());
        const auto count = [&](kernel::FaultKind kind) { return std::ranges::count(faults.value, kind, &kernel::Fault::kind); };
        note->setText(QStringList{Tr("Open edges now: %1").arg(count(kernel::FaultKind::OpenEdge)),
                                  Tr("Tiny edges: %1").arg(count(kernel::FaultKind::SmallEdge)),
                                  Tr("Narrow faces: %1").arg(count(kernel::FaultKind::Sliver)),
                                  Tr("Damaged faces: %1").arg(count(kernel::FaultKind::BadFace))}
                          .join(QLatin1Char('\n')));
    });
}

void FeatureForm::Thicken() {
    SurfaceFaces(Tr("Select one or more faces that touch"));
    Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.5);
    auto* middle = Check(param::kSymmetric, "symmetric", Tr("Half on either side"));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("To the other side"));
    OnChange([=, this]() { panel_.SetShown(flipped, !middle->isChecked()); });
}

void FeatureForm::EditFitted() {
    using Fitted = kernel::FittedSurface::Kind;
    const auto kind = static_cast<Fitted>(Whole(param::kKind, 0));
    if (kind == Fitted::Cylinder || kind == Fitted::Ball || kind == Fitted::Ring) {
        Positive(param::kDiameter, "diameter", Tr("Diameter:"), 10.0);
    }
    if (kind == Fitted::Ring) {
        Positive(param::kRadius, "radius", Tr("Radius of the rounding:"), 1.0);
    } else if (kind == Fitted::Cone) {
        Angle(param::kAngleDeg, "angle", Tr("Angle, from side to side:"), 90.0, 0.2, 179.8);
    } else if (kind == Fitted::Plane) {
        Length(param::kOffset, "offset", Tr("Move it out by:"), 0.0);
    }
    Length(param::kExtendBy, "extendBy", Tr("Extend every side by:"), 0.0, 0.0);
}

void FeatureForm::EditFreeform() {
    Length(param::kLimit, "limit", Tr("Stay within (0 = automatic):"), 0.0, 0.0)
        ->setToolTip(Tr("How far the scan may be from the surface. A larger distance gives a smoother surface."));
    Choice(param::kKind, "meeting", Tr("Meet other surfaces:"), {Tr("Not smoothly"), Tr("Smoothly (tangent)"), Tr("Very smoothly (same curvature)")}, 1);
    Length(param::kExtendBy, "extendBy", Tr("Extend past edges by:"), 1.0, 0.0);
}

void FeatureForm::EditScanSolid() {
    if (document::IsScanCover(start_.text)) {
        panel_.AddNote(QStringLiteral("follows"))->setText(Tr("This solid follows the scan where it had no surface. Change the size of its surfaces in their own steps. "
                                                     "For other surfaces, delete this step and use Make Solid again."));
        return;
    }
    auto* scan = panel_.AddPickField(QStringLiteral("toolBody"), Tr("Scan:"), {nullptr, Tr("Select a mesh"), {Kind::Body}, false, false, false, true, {}});
    auto* surfaces = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Surfaces:"),
                                         {nullptr, Tr("Select the surfaces of the scan"), {Kind::Body}, true, true, false, true, {}});
    Fill(scan, Kind::Body, {}, {start_.toolBodyId});
    Fill(surfaces, Kind::Body, {}, start_.toolBodyIds);
    OnRead([scan, surfaces](FeatureNode& f) {
        f.toolBodyId = scan->BodyId();
        f.toolBodyIds = surfaces->Ids(Kind::Body);
    });
    Length(param::kExtendBy, "extendBy", Tr("Extend every surface by:"), 1.0, 0.0)->setToolTip(Tr("Surfaces have to cross to close the solid"));
    Positive(param::kGap, "gap", Tr("Join surfaces closer than:"), 0.1)->setToolTip(Tr("Pieces of the same surface that differ by less become one"));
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

void FeatureForm::UndoTrim() {
    auto* items = Pick("items", Tr("Restore:"), Tr("Select a face, or an edge of an opening"), {Kind::Edge, Kind::Face}, true);
    Fill(items, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    Fill(items, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    if (const auto surfaces = SurfaceBodies(); IsNew() && items->items.empty() && surfaces.size() == 1) {
        if (const auto faces = workspace_.session_.ListFaces(surfaces.front()); faces.size() == 1) {
            Fill(items, Kind::Face, surfaces.front(), {faces.front().id});
        }
    }
    auto* outline = Check(param::kOutline, "outline", Tr("Restore the outline of the faces, too"));
    OnChange([=, this]() { panel_.SetShown(outline, !items->Ids(Kind::Face).empty()); });
    OnRead([items](FeatureNode& f) {
        f.targetBodyId = items->BodyId();
        f.targetEdgeIds = items->Ids(Kind::Edge);
        f.targetFaceIds = items->Ids(Kind::Face);
    });
}

void FeatureForm::TakeApart() {
    SurfaceFaces(Tr("Select the faces to take off"));
    Check(param::kEach, "each", Tr("Separate the faces from each other"), IsNew());
}

namespace {

/// Thin arrows of this length on the back of a surface, spread evenly.
std::vector<std::vector<kernel::Vec3>> ArrowsOnBack(const kernel::SurfaceSamples& surface, double length) {
    std::vector<std::vector<kernel::Vec3>> arrows;
    constexpr std::size_t kArrows = 24;
    const std::size_t step = std::max<std::size_t>(1, surface.triangles.size() / kArrows);
    for (std::size_t i = step / 2; i < surface.triangles.size(); i += step) {
        kernel::Vec3 from;
        kernel::Vec3 way;
        for (const auto corner : surface.triangles[i]) {
            const auto& p = surface.points[corner];
            const auto& n = surface.normals[corner];
            from = {from.x + p[0] / 3.0, from.y + p[1] / 3.0, from.z + p[2] / 3.0};
            way = {way.x - n[0] / 3.0, way.y - n[1] / 3.0, way.z - n[2] / 3.0};
        }
        // The head lies in a plane with the arrow, `aside` from it to both sides.
        const kernel::Vec3 aside = std::abs(way.z) < 0.7 ? kernel::Vec3{way.y, -way.x, 0.0} : kernel::Vec3{0.0, way.z, -way.y};
        const auto at = [&](double along, double across) {
            return kernel::Vec3{from.x + length * (along * way.x + across * aside.x), from.y + length * (along * way.y + across * aside.y),
                                from.z + length * (along * way.z + across * aside.z)};
        };
        arrows.push_back({from, at(1.0, 0.0), at(0.75, 0.12), at(1.0, 0.0), at(0.75, -0.12)});
    }
    return arrows;
}

} // namespace

void FeatureForm::TurnOver() {
    auto* body = TargetBody(Tr("Select a surface"));
    if (const auto surfaces = SurfaceBodies(); body->items.empty() && surfaces.size() == 1) {
        Fill(body, Kind::Body, {}, surfaces);
    }
    auto* note = panel_.AddNote(QStringLiteral("front"));
    note->setText(Tr("The arrows point to the new front."));
    auto* view = workspace_.viewport_;
    // Takes the arrows away together with the panel
    const std::shared_ptr<void> arrows(nullptr, [view](void*) {
        if (view) {
            view->SetGuides({});
        }
    });
    OnChange([this, body, note, view, arrows]() {
        const auto shape = workspace_.session_.GetBodyShape(body->BodyId());
        const auto samples = shape ? kernel::SampleSurface(shape.value) : kernel::Result<kernel::SurfaceSamples>::Failure(shape.error);
        note->setVisible(samples.ok);
        if (!view) {
            return;
        }
        viewport::Guides guides;
        const auto box = shape ? kernel::KernelAdapter::ComputeBoundingBox(shape.value) : kernel::Result<kernel::BoundingBox>::Failure({});
        if (samples && box) {
            guides.chosenLines =
                ArrowsOnBack(samples.value, 0.12 * std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()));
        }
        view->SetGuides(guides);
    });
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

QComboBox* FeatureForm::SmoothnessInput(const char* param, const char* name, const QString& label) {
    auto* choice = Choice(param, name, label,
                          {Tr("Touching (G0)"), Tr("Tangent (G1)"), Tr("Same curvature (G2)"), Tr("Flowing (G3)")}, 2);
    choice->setToolTip(Tr("How smoothly it goes on from the face at the edge"));
    return choice;
}

void FeatureForm::FillTwoEdges(PickField* first, PickField* second) {
    const auto isEdge = [](const auto& item) { return item.kind == Kind::Edge; };
    if (IsNew() && offeredItems_.size() == 2 && std::ranges::all_of(offeredItems_, isEdge)) {
        const auto items = offeredItems_;
        panel_.SetItems(first, {items[0]});
        panel_.SetItems(second, {items[1]});
    }
}

void FeatureForm::Blend() {
    auto* first = Pick("edges", Tr("First edges:"), Tr("Select edges that follow on each other"), {Kind::Edge}, true);
    Fill(first, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    auto* smoothness = SmoothnessInput(param::kSmoothness, "smoothness", Tr("First side:"));
    auto* tension = Number(param::kTension, "tension", Tr("First tension:"), Unit::Ratio, 1.0, 0.05, 5.0);
    auto* other = Check(param::kOtherSide, "otherFace", Tr("From the other face at the first edges"));
    auto* second = Pick("secondEdges", Tr("Second edges:"), Tr("Select the edges on the other side"), {Kind::Edge}, true);
    Fill(second, Kind::Edge, start_.toolBodyId, start_.toolEdgeIds);
    auto* smoothness2 = SmoothnessInput(param::kSmoothness2, "smoothness2", Tr("Second side:"));
    auto* tension2 = Number(param::kTension2, "tension2", Tr("Second tension:"), Unit::Ratio, 1.0, 0.05, 5.0);
    auto* other2 = Check(param::kOtherSide2, "otherFace2", Tr("From the other face at the second edges"));
    FillTwoEdges(first, second);
    OnChange([=, this]() {
        for (const auto& [choice, pull, face] : {std::tuple{smoothness, tension, other}, std::tuple{smoothness2, tension2, other2}}) {
            panel_.SetShown(pull, choice->currentIndex() > 0);
            panel_.SetShown(face, choice->currentIndex() > 0);
        }
    });
    OnRead([first, second](FeatureNode& f) {
        f.targetBodyId = first->BodyId();
        f.targetEdgeIds = first->Ids(Kind::Edge);
        f.toolBodyId = second->BodyId();
        f.toolEdgeIds = second->Ids(Kind::Edge);
    });
}

void FeatureForm::Match() {
    auto* own = Pick("edges", Tr("Edge to move:"), Tr("Select an open edge of the surface that may change"), {Kind::Edge});
    Fill(own, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    auto* goal = Pick("secondEdges", Tr("Match with:"), Tr("Select the edge that it should meet"), {Kind::Edge});
    Fill(goal, Kind::Edge, start_.toolBodyId, start_.toolEdgeIds);
    FillTwoEdges(own, goal);
    auto* smoothness = SmoothnessInput(param::kSmoothness, "smoothness", Tr("Goes on:"));
    Number(param::kReachPercent, "reach", Tr("Part that changes (%):"), Unit::Ratio, 100.0, 5.0, 100.0)
        ->setToolTip(Tr("Counted from the edge. 100 lets all of the face bend, and its far edge stays"));
    Check(param::kNearest, "nearest", Tr("Keep the length of the edge"))
        ->setToolTip(Tr("Takes the nearest points of the other edge instead of all of it"));
    auto* other = Check(param::kOtherSide, "otherFace", Tr("From the other face at the edge"));
    OnChange([=, this]() { panel_.SetShown(other, smoothness->currentIndex() > 0); });
    OnRead([own, goal](FeatureNode& f) {
        f.targetBodyId = own->BodyId();
        f.targetEdgeIds = own->Ids(Kind::Edge);
        f.toolBodyId = goal->BodyId();
        f.toolEdgeIds = goal->Ids(Kind::Edge);
    });
}

} // namespace spark3d::ui::desktop
