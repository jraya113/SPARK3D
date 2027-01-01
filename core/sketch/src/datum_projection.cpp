// Planes, axes and points of the model as references in a sketch.
#include "spark3d/sketch/datum_projection.hpp"

#include "sketch_geometry.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
#include <utility>

namespace spark3d::sketch {

using document::DatumKind;
using document::SketchCurve;
using document::SketchData;
using kernel::Vec2;
using kernel::Vec3;
using Trace = ProjectedDatum::Trace;

namespace {

constexpr double kParallel = 1.0e-6; // The sine of the angle
constexpr double kSame = 1.0e-7;     // Millimeters

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// A line through `at`. It starts at the same place and runs the same way however it was given.
void SetLine(ProjectedDatum& out, const Vec2& at, Vec2 way) {
    const double length = std::hypot(way.u, way.v);
    way = {way.u / length, way.v / length};
    if (way.u < -kParallel || (std::abs(way.u) <= kParallel && way.v < 0.0)) {
        way = {-way.u, -way.v};
    }
    const double along = at.u * way.u + at.v * way.v;
    out.trace = Trace::Line;
    out.at = {at.u - along * way.u, at.v - along * way.v};
    out.way = way;
}

void SetPoint(ProjectedDatum& out, const Vec2& at) {
    out.trace = Trace::Point;
    out.at = at;
}

ProjectedDatum Projected(const document::Datum& datum, const FaceSketch& plane) {
    ProjectedDatum out;
    out.id = datum.id;
    out.name = datum.name;
    out.kind = datum.kind;
    out.shown = datum.shown;
    const Vec2 origin = plane.ProjectPointToPlane(datum.place.origin);
    if (datum.kind == DatumKind::Point) {
        SetPoint(out, origin);
        return out;
    }
    // The normal of a plane, or the direction of an axis, seen from the sketch
    const Vec3 tip{datum.place.origin.x + datum.place.normal.x, datum.place.origin.y + datum.place.normal.y,
                   datum.place.origin.z + datum.place.normal.z};
    const Vec2 end = plane.ProjectPointToPlane(tip);
    const Vec2 normal{end.u - origin.u, end.v - origin.v};
    const double length = std::hypot(normal.u, normal.v);
    if (datum.kind == DatumKind::Axis) {
        length < kParallel ? SetPoint(out, origin) : SetLine(out, origin, normal);
        return out;
    }
    if (length < kParallel) {
        out.problem = datum.name + " is parallel to the sketch, so it does not cross it";
        return out;
    }
    const Vec3 start = plane.PlaneToWorld({});
    const Vec3& on = datum.place.origin;
    const double distance = Dot(datum.place.normal, {on.x - start.x, on.y - start.y, on.z - start.z}) / (length * length);
    SetLine(out, {normal.u * distance, normal.v * distance}, {-normal.v, normal.u});
    return out;
}

/// Whether this is the origin or an axis of a sketch on a plane of the origin.
bool IsOwn(const ProjectedDatum& datum, const document::FeatureNode& sketch) {
    const auto plane = sketch.parameters.find(document::param::kPlane);
    const bool isFixed = sketch.targetFaceId.empty() && sketch.referenceFeatureId.empty() && plane != sketch.parameters.end() &&
                         plane->second >= 0.0 && plane->second < 3.0;
    const bool isLevel = std::abs(datum.way.u) < kParallel || std::abs(datum.way.v) < kParallel;
    return isFixed && datum.id.starts_with("origin/") && datum.trace != Trace::None && isLevel && std::hypot(datum.at.u, datum.at.v) < kSame;
}

/// The places of the two points that keep a line. Neither is the origin of the sketch, which has a point of its own.
std::pair<Vec2, Vec2> EndsOf(const ProjectedDatum& datum) {
    return {{datum.at.u - datum.way.u, datum.at.v - datum.way.v}, {datum.at.u + datum.way.u, datum.at.v + datum.way.v}};
}

} // namespace

std::vector<ProjectedDatum> ProjectDatums(const document::ICommandSession& session, const document::FeatureNode& sketch) {
    FaceSketch plane;
    plane.SetPlane(sketch.plane);
    std::set<std::string, std::less<>> later; // They may stand on the sketch.
    const auto features = session.ListFeatures();
    const auto self = std::find_if(features.begin(), features.end(), [&](const auto& f) { return !sketch.id.empty() && f.id == sketch.id; });
    for (auto f = self; f != features.end(); ++f) {
        later.insert(f->id);
    }
    std::vector<ProjectedDatum> out;
    for (const auto& datum : document::ListDatums(session)) {
        if (!later.contains(datum.id)) {
            out.push_back(Projected(datum, plane));
            out.back().isOwn = IsOwn(out.back(), sketch);
        }
    }
    return out;
}

bool SketchEditor::IsDatumLine(const SketchCurve& curve) {
    return curve.fixed && curve.construction && curve.sourceBodyId.empty() && !curve.sourceEdgeId.empty() &&
           curve.kind == kernel::SketchCurveKind::Line;
}

EditError SketchEditor::Project(const ProjectedDatum& datum) {
    if (datum.trace == Trace::None) {
        return datum.problem.empty() ? "This cannot be projected" : datum.problem;
    }
    return Edit([&]() -> EditError {
        const auto curve = std::find_if(data_.curves.begin(), data_.curves.end(),
                                        [&](const auto& c) { return IsDatumLine(c) && c.sourceEdgeId == datum.id; });
        const auto point = std::find_if(data_.points.begin(), data_.points.end(), [&](const auto& p) { return p.source == datum.id; });
        const bool isLine = datum.trace == Trace::Line;
        if (isLine ? point != data_.points.end() : curve != data_.curves.end()) {
            return datum.name + " was turned. Delete its projection and project it again";
        }
        if (datum.isOwn && curve == data_.curves.end() && point == data_.points.end()) {
            isLine ? AxisLine(std::abs(datum.way.u) < 0.5) : OriginPoint();
            return {};
        }
        const auto [start, end] = EndsOf(datum);
        if (curve != data_.curves.end()) {
            PointRef(curve->points[0]).at = start;
            PointRef(curve->points[1]).at = end;
        } else if (point != data_.points.end()) {
            point->at = datum.at;
        } else if (isLine) {
            const int first = AddPoint(start);
            data_.points.back().fixed = true;
            const int second = AddPoint(end);
            data_.points.back().fixed = true;
            AddCurve({0, kernel::SketchCurveKind::Line, {first, second}, 0.0, true, true, {}, datum.id});
        } else {
            AddPoint(datum.at);
            data_.points.back().fixed = true;
            data_.points.back().source = datum.id;
        }
        return {};
    });
}

std::vector<std::string> RefreshProjections(SketchEditor& editor, const std::vector<ProjectedEdge2D>& edges,
                                            const std::vector<ProjectedDatum>& datums) {
    std::vector<std::string> lost;
    const auto follow = [&](const std::string& id) {
        const auto datum = std::find_if(datums.begin(), datums.end(), [&](const auto& d) { return d.id == id; });
        if (datum == datums.end() || !editor.Project(*datum).empty()) {
            lost.push_back(datum == datums.end() ? id : datum->name);
        }
    };
    const SketchData before = editor.Data();
    for (const auto& curve : before.curves) {
        if (curve.sourceEdgeId.empty()) {
            continue;
        }
        if (SketchEditor::IsDatumLine(curve)) {
            follow(curve.sourceEdgeId);
            continue;
        }
        const auto edge = std::find_if(edges.begin(), edges.end(),
                                       [&](const auto& e) { return e.bodyId == curve.sourceBodyId && e.edgeId == curve.sourceEdgeId; });
        if (edge == edges.end() || !editor.Project(*edge).empty()) {
            lost.push_back(curve.sourceEdgeId);
        }
    }
    for (const auto& point : before.points) {
        if (!point.source.empty()) {
            follow(point.source);
        }
    }
    return lost;
}

} // namespace spark3d::sketch
