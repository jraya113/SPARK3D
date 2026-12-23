// The panels of work planes, work axes and work points. See feature_form.hpp.
#include "feature_form.hpp"

#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;
using document::WorkAxisKind;
using document::WorkPlaneKind;
using document::WorkPointKind;

namespace {

constexpr const char* kCenterPoint = "origin/center";

template <typename Kind>
Kind KindOf(const QComboBox* choice) {
    return static_cast<Kind>(choice->currentIndex());
}

/// Leaves out what belongs to another kind.
void KeepOnly(FeatureNode& f, const std::vector<std::string>& names) {
    const auto isOther = [&](const auto& each) {
        return each.first != param::kKind && std::find(names.begin(), names.end(), each.first) == names.end();
    };
    std::erase_if(f.parameters, isOther);
    std::erase_if(f.formulas, isOther);
}

} // namespace

PickField* FeatureForm::WorkEdges(const char* name, const QString& label, const QString& request, bool many) {
    auto* edges = Pick(name, label, request, {Kind::Edge}, many);
    if (edges->items.empty()) {
        auto ids = start_.targetEdgeIds;
        if (!many && ids.size() > 1) {
            ids.resize(1);
        }
        Fill(edges, Kind::Edge, start_.targetBodyId, ids);
    }
    OnRead([edges](FeatureNode& f) {
        if (edges->shown) {
            f.targetBodyId = edges->BodyId();
            f.targetEdgeIds = edges->Ids(Kind::Edge);
        }
    });
    return edges;
}

std::vector<QComboBox*> FeatureForm::WorkPoints(int count) {
    const std::vector<QString> labels{Tr("1st point:"), Tr("2nd point:"), Tr("3rd point:")};
    std::vector<QComboBox*> points;
    for (int i = 0; i < count; ++i) {
        const auto at = static_cast<std::size_t>(i);
        auto* point = panel_.AddChoice(QStringLiteral("point%1").arg(i + 1), labels[at], {});
        point->addItem(Tr("Center Point"), QString::fromLatin1(kCenterPoint));
        workspace_.AddReferences(point, FeatureType::WorkPoint);
        point->setToolTip(Tr("Add the points with Work Point first"));
        const int saved = at < start_.referenceFeatureIds.size()
                              ? point->findData(QString::fromStdString(start_.referenceFeatureIds[at]))
                              : -1;
        point->setCurrentIndex(saved >= 0 ? saved : std::min(i, point->count() - 1));
        points.push_back(point);
    }
    return points;
}

namespace {

std::vector<std::string> ChosenPoints(const std::vector<QComboBox*>& points) {
    std::vector<std::string> ids;
    for (const auto* point : points) {
        ids.push_back(point->currentData().toString().toStdString());
    }
    return ids;
}

} // namespace

void FeatureForm::WorkPlane() {
    const auto offered = offered_.kind;
    auto* kind = Choice(param::kKind, "kind", Tr("Kind:"),
                        {Tr("Offset from a plane"), Tr("At an angle"), Tr("Midway between two planes"), Tr("Through three points"),
                         Tr("Through two edges"), Tr("Tangent to a round face"), Tr("Across a path")}, 0);
    auto* base = panel_.AddChoice(QStringLiteral("base"), Tr("Parallel to:"),
                                  {Tr("YZ Plane"), Tr("XZ Plane"), Tr("XY Plane"), Tr("A flat face")});
    auto* face = TargetFace(Tr("Select a face"));
    base->setCurrentIndex(face->items.empty() ? Whole(param::kPlane, 2) : 3);
    auto* edge = WorkEdges("edge", Tr("Around edge:"), Tr("Select a straight edge that runs along the plane"), false);
    auto* edges = WorkEdges("edges", Tr("Edges:"), Tr("Select edges"), true);
    const auto points = WorkPoints(3);
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* planeFace = panel_.findChild<QToolButton*>(QStringLiteral("planeFace"));
    auto* offset = Length(param::kOffset, "offset", Tr("Offset:"), IsNew() ? 10.0 : 0.0);
    AddArrow("offset", offset, [=, this]() -> std::optional<viewport::Handle> {
        if (KindOf<WorkPlaneKind>(kind) != WorkPlaneKind::Offset) {
            return std::nullopt;
        }
        viewport::Handle handle;
        handle.value = offset->value();
        if (base->currentIndex() < 3) {
            FeatureNode standard;
            standard.type = FeatureType::Sketch;
            standard.parameters[param::kPlane] = base->currentIndex();
            const auto from = workspace_.session_.PlaneForSketch(standard);
            if (!from) {
                return std::nullopt;
            }
            handle.origin = from.value.origin;
            handle.direction = from.value.normal;
            return handle;
        }
        const auto info = InfoOf(face);
        if (!info) {
            return std::nullopt;
        }
        handle.origin = info->centroid;
        handle.direction = info->normal;
        return handle;
    });
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), IsNew() ? 45.0 : 0.0);
    auto* distance = Length(param::kDistance, "distance", Tr("Distance from the start:"), 0.0, 0.0);
    if (IsNew() && offered == Kind::Edge) {
        kind->setCurrentIndex(static_cast<int>(WorkPlaneKind::Angle));
    } else if (IsNew() && FaceDiameter(face) > 0.0) {
        kind->setCurrentIndex(static_cast<int>(WorkPlaneKind::Tangent));
        angle->setValue(0.0);
    }
    OnChange([=, this]() {
        const auto is = [now = KindOf<WorkPlaneKind>(kind)](auto... kinds) { return ((now == kinds) || ...); };
        const bool second = is(WorkPlaneKind::Angle, WorkPlaneKind::Midway, WorkPlaneKind::Tangent);
        panel_.SetShown(base, is(WorkPlaneKind::Offset));
        panel_.SetShown(face->button, is(WorkPlaneKind::Midway, WorkPlaneKind::Tangent) ||
                                          (is(WorkPlaneKind::Offset) && base->currentIndex() == 3));
        panel_.SetShown(edge->button, is(WorkPlaneKind::Angle));
        panel_.SetShown(edges->button, is(WorkPlaneKind::TwoEdges, WorkPlaneKind::AlongPath));
        for (auto* point : points) {
            panel_.SetShown(point, is(WorkPlaneKind::ThreePoints));
        }
        panel_.SetShown(plane, second);
        panel_.SetShown(planeFace, second && plane->currentIndex() == plane->count() - 1);
        panel_.SetShown(offset, is(WorkPlaneKind::Offset));
        panel_.SetShown(angle, is(WorkPlaneKind::Angle, WorkPlaneKind::Tangent));
        panel_.SetShown(distance, is(WorkPlaneKind::AlongPath));
    });
    OnRead([=](FeatureNode& f) {
        const auto now = KindOf<WorkPlaneKind>(kind);
        if (!face->shown && !edge->shown && !edges->shown) {
            f.targetBodyId.clear();
        }
        if (!edge->shown && !edges->shown) {
            f.targetEdgeIds.clear();
        }
        f.referenceFeatureIds = now == WorkPlaneKind::ThreePoints ? ChosenPoints(points) : std::vector<std::string>{};
        switch (now) {
        case WorkPlaneKind::Offset:
            f.referenceFeatureId.clear();
            KeepOnly(f, {param::kOffset});
            if (base->currentIndex() < 3) {
                f.parameters[param::kPlane] = base->currentIndex();
            }
            return;
        case WorkPlaneKind::Angle:
        case WorkPlaneKind::Tangent: KeepOnly(f, {param::kPlane, param::kAngleDeg}); return;
        case WorkPlaneKind::Midway: KeepOnly(f, {param::kPlane}); return;
        case WorkPlaneKind::AlongPath: KeepOnly(f, {param::kDistance}); break;
        case WorkPlaneKind::ThreePoints:
        case WorkPlaneKind::TwoEdges: KeepOnly(f, {}); break;
        }
        f.referenceFeatureId.clear();
    });
}

void FeatureForm::WorkAxis() {
    const auto offered = offered_.kind;
    auto* kind = Choice(param::kKind, "kind", Tr("Kind:"),
                        {Tr("Along an axis or a round face"), Tr("Along an edge"), Tr("Through two points"),
                         Tr("Where two planes meet")}, 0);
    auto* base = panel_.AddChoice(QStringLiteral("base"), Tr("Direction:"),
                                  {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis"), Tr("The axis of a round face")});
    auto* face = TargetFace(Tr("Select a face"));
    base->setCurrentIndex(face->items.empty() ? Whole(param::kAxis, 2) : 3);
    auto* edge = WorkEdges("edge", Tr("Edge:"), Tr("Select a straight or a round edge"), false);
    const auto points = WorkPoints(2);
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* planeFace = panel_.findChild<QToolButton*>(QStringLiteral("planeFace"));
    const std::vector<ValueBox*> through{Length(param::kDx, "x", Tr("Through X:"), 0.0),
                                         Length(param::kDy, "y", Tr("Through Y:"), 0.0),
                                         Length(param::kDz, "z", Tr("Through Z:"), 0.0)};
    if (IsNew() && offered == Kind::Edge) {
        kind->setCurrentIndex(static_cast<int>(WorkAxisKind::Edge));
    } else if (IsNew() && !face->items.empty() && FaceDiameter(face) <= 0.0) {
        kind->setCurrentIndex(static_cast<int>(WorkAxisKind::TwoPlanes));
    }
    OnChange([=, this]() {
        const auto now = KindOf<WorkAxisKind>(kind);
        const bool standard = now == WorkAxisKind::Standard;
        const bool meet = now == WorkAxisKind::TwoPlanes;
        panel_.SetShown(base, standard);
        panel_.SetShown(face->button, meet || (standard && base->currentIndex() == 3));
        panel_.SetShown(edge->button, now == WorkAxisKind::Edge);
        for (auto* point : points) {
            panel_.SetShown(point, now == WorkAxisKind::TwoPoints);
        }
        panel_.SetShown(plane, meet);
        panel_.SetShown(planeFace, meet && plane->currentIndex() == plane->count() - 1);
        for (auto* box : through) {
            panel_.SetShown(box, standard && base->currentIndex() < 3);
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto now = KindOf<WorkAxisKind>(kind);
        if (!face->shown && !edge->shown) {
            f.targetBodyId.clear();
        }
        if (!edge->shown) {
            f.targetEdgeIds.clear();
        }
        f.referenceFeatureIds = now == WorkAxisKind::TwoPoints ? ChosenPoints(points) : std::vector<std::string>{};
        if (now == WorkAxisKind::TwoPlanes) {
            KeepOnly(f, {param::kPlane});
            return;
        }
        f.referenceFeatureId.clear();
        if (now == WorkAxisKind::Standard && base->currentIndex() < 3) {
            KeepOnly(f, {param::kDx, param::kDy, param::kDz});
            f.parameters[param::kAxis] = base->currentIndex();
        } else {
            KeepOnly(f, {});
        }
    });
}

void FeatureForm::WorkPoint() {
    const auto offered = offered_;
    auto* kind = Choice(param::kKind, "kind", Tr("Kind:"),
                        {Tr("At coordinates"), Tr("On an edge"), Tr("Where two edges meet"), Tr("Center of a round edge"),
                         Tr("Where an edge meets a plane")}, 0);
    const bool startsWithTwo = offeredItems_.size() == 2 && offered.kind == Kind::Edge;
    // A field takes the selected edges when it is made, so the one that fits comes first.
    PickField* edges = nullptr;
    PickField* edge = nullptr;
    if (startsWithTwo) {
        edges = WorkEdges("edges", Tr("Edges:"), Tr("Select two edges"), true);
        edge = WorkEdges("edge", Tr("Edge:"), Tr("Select an edge"), false);
    } else {
        edge = WorkEdges("edge", Tr("Edge:"), Tr("Select an edge"), false);
        edges = WorkEdges("edges", Tr("Edges:"), Tr("Select two edges"), true);
    }
    auto* place = Choice(param::kPosition, "position", Tr("Place:"), {Tr("Start"), Tr("Middle"), Tr("End")}, 1);
    auto* plane = PlaneInputs(Tr("Plane:"), 2);
    auto* planeFace = panel_.findChild<QToolButton*>(QStringLiteral("planeFace"));
    const std::vector<ValueBox*> at{Length(param::kDx, "x", Tr("X:"), 0.0), Length(param::kDy, "y", Tr("Y:"), 0.0),
                                    Length(param::kDz, "z", Tr("Z:"), 0.0)};
    if (IsNew() && offered.kind == Kind::Edge) {
        auto start = startsWithTwo ? WorkPointKind::EdgesMeet : WorkPointKind::OnEdge;
        for (const auto& each : workspace_.session_.ListEdges(offered.bodyId)) {
            if (!startsWithTwo && each.id == offered.subId && each.info.curveType == kernel::EdgeCurveType::Circle) {
                start = WorkPointKind::CircleCenter;
            }
        }
        kind->setCurrentIndex(static_cast<int>(start));
    }
    OnChange([=, this]() {
        const auto now = KindOf<WorkPointKind>(kind);
        const bool meet = now == WorkPointKind::LineAndPlane;
        panel_.SetShown(edge->button, now == WorkPointKind::OnEdge || now == WorkPointKind::CircleCenter || meet);
        panel_.SetShown(edges->button, now == WorkPointKind::EdgesMeet);
        panel_.SetShown(place, now == WorkPointKind::OnEdge);
        panel_.SetShown(plane, meet);
        panel_.SetShown(planeFace, meet && plane->currentIndex() == plane->count() - 1);
        for (auto* box : at) {
            panel_.SetShown(box, now == WorkPointKind::Coordinates);
        }
    });
    OnRead([=](FeatureNode& f) {
        const auto now = KindOf<WorkPointKind>(kind);
        if (now == WorkPointKind::LineAndPlane) {
            KeepOnly(f, {param::kPlane});
            return;
        }
        f.referenceFeatureId.clear();
        if (now == WorkPointKind::Coordinates) {
            f.targetBodyId.clear();
            f.targetEdgeIds.clear();
            KeepOnly(f, {param::kDx, param::kDy, param::kDz});
        } else if (now == WorkPointKind::OnEdge) {
            KeepOnly(f, {param::kPosition});
        } else {
            KeepOnly(f, {});
        }
    });
}

} // namespace spark3d::ui::desktop
