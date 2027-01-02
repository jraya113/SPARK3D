#include "spark3d/sketch/parametric_sketch.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::sketch {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kPointTol = 1.0e-7;

double Dot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

kernel::Vec3 Normalize(const kernel::Vec3& v, const kernel::Vec3& fallback) {
    const double len = std::sqrt(Dot(v, v));
    if (len <= 1.0e-12) {
        return fallback;
    }
    return {v.x / len, v.y / len, v.z / len};
}

double Dist2D(const kernel::Vec2& a, const kernel::Vec2& b) {
    const double du = a.u - b.u;
    const double dv = a.v - b.v;
    return std::sqrt(du * du + dv * dv);
}

double PointToSegmentDistance(
    const kernel::Vec2& p,
    const kernel::Vec2& a,
    const kernel::Vec2& b) {
    const double abU = b.u - a.u;
    const double abV = b.v - a.v;
    const double lenSq = abU * abU + abV * abV;
    if (lenSq <= 1.0e-12) {
        return Dist2D(p, a);
    }
    const double t = std::max(0.0, std::min(1.0, ((p.u - a.u) * abU + (p.v - a.v) * abV) / lenSq));
    return Dist2D(p, {a.u + t * abU, a.v + t * abV});
}

} // namespace

kernel::Vec3 FaceSketch::YDir() const {
    const kernel::Vec3 n = Normalize(plane_.normal, {0.0, 0.0, 1.0});
    const kernel::Vec3 x = Normalize(plane_.xDir, {1.0, 0.0, 0.0});
    return Normalize(Cross(n, x), {0.0, 1.0, 0.0});
}

kernel::Vec2 FaceSketch::ProjectPointToPlane(const kernel::Vec3& worldPt) const {
    const kernel::Vec3 d{
        worldPt.x - plane_.origin.x,
        worldPt.y - plane_.origin.y,
        worldPt.z - plane_.origin.z,
    };
    const kernel::Vec3 x = Normalize(plane_.xDir, {1.0, 0.0, 0.0});
    const kernel::Vec3 y = YDir();
    return {Dot(d, x), Dot(d, y)};
}

kernel::Vec3 FaceSketch::PlaneToWorld(const kernel::Vec2& uv) const {
    const kernel::Vec3 x = Normalize(plane_.xDir, {1.0, 0.0, 0.0});
    const kernel::Vec3 y = YDir();
    return {
        plane_.origin.x + uv.u * x.x + uv.v * y.x,
        plane_.origin.y + uv.u * x.y + uv.v * y.y,
        plane_.origin.z + uv.u * x.z + uv.v * y.z,
    };
}

bool FaceSketch::AnchorToFace(
    const document::ICommandSession& session,
    std::string_view bodyId,
    std::string_view faceId,
    std::string* errorOut) {
    const auto pRes = session.GetFacePlane(bodyId, faceId);
    if (!pRes) {
        if (errorOut) *errorOut = pRes.error;
        return false;
    }
    anchored_ = true;
    parentBodyId_ = std::string(bodyId);
    parentFaceId_ = std::string(faceId);
    plane_ = pRes.value;
    return true;
}

void FaceSketch::SetPlane(const kernel::Plane3& plane) {
    anchored_ = true;
    parentBodyId_.clear();
    parentFaceId_.clear();
    plane_ = plane;
}

std::vector<ProjectedEdge2D> FaceSketch::ProjectModel(const document::ICommandSession& session) const {
    std::vector<ProjectedEdge2D> out;
    for (const auto& body : session.ListBodies()) {
        for (const auto& source : session.ListEdges(body.id)) {
            ProjectedEdge2D edge;
            edge.bodyId = body.id;
            edge.edgeId = source.id;
            edge.valid = ProjectCurve(session, source, edge);
            if (edge.valid) {
                out.push_back(std::move(edge));
            }
        }
    }
    return out;
}

std::vector<ProjectedEdge2D> FaceSketch::ProjectShape(const kernel::Shape& shape) const {
    std::vector<ProjectedEdge2D> out;
    const auto edges = kernel::KernelAdapter::EnumerateEdges(shape);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        ProjectedEdge2D edge;
        edge.valid = ProjectCurve([&]() { return kernel::Result<kernel::Shape>::Success(shape); }, edges[i], static_cast<int>(i), edge);
        if (edge.valid) {
            out.push_back(std::move(edge));
        }
    }
    return out;
}

bool FaceSketch::ProjectCurve(
    const document::ICommandSession& session,
    const document::EdgeRef& source,
    ProjectedEdge2D& edge) const {
    return ProjectCurve([&]() { return session.GetBodyShape(edge.bodyId); }, source.info, source.currentIndex, edge);
}

bool FaceSketch::ProjectCurve(
    const std::function<kernel::Result<kernel::Shape>()>& bodyShape,
    const kernel::EdgeInfo& info,
    int index,
    ProjectedEdge2D& edge) const {
    edge.start = ProjectPointToPlane(info.start);
    edge.end = ProjectPointToPlane(info.end);
    edge.center = {};
    edge.radius = 0.0;
    edge.points.clear();

    if (info.curveType == kernel::EdgeCurveType::Line) {
        edge.kind = Dist2D(edge.start, edge.end) <= kPointTol ? ProjectedCurveKind::Point
                                                              : ProjectedCurveKind::Line;
        return true;
    }

    const kernel::Vec3 normal = Normalize(plane_.normal, {0.0, 0.0, 1.0});
    const double facing = Dot(info.axis, normal);
    if (info.curveType == kernel::EdgeCurveType::Circle && std::abs(facing) > 1.0 - 1.0e-9) {
        edge.kind = info.closed ? ProjectedCurveKind::Circle : ProjectedCurveKind::Arc;
        edge.center = ProjectPointToPlane(info.center);
        edge.radius = info.radius;
        if (facing < 0.0) {
            std::swap(edge.start, edge.end); // seen from behind, the arc runs the other way
        }
        return true;
    }

    const auto body = bodyShape();
    if (!body) {
        return false;
    }
    const auto samples = kernel::KernelAdapter::SampleEdge(body.value, index);
    if (!samples) {
        return false;
    }
    edge.kind = ProjectedCurveKind::Polyline;
    edge.points.reserve(samples.value.size());
    for (const auto& p : samples.value) {
        edge.points.push_back(ProjectPointToPlane(p));
    }
    return true;
}

bool FaceSketch::RecomputeProjectedEdge(
    const document::ICommandSession& session,
    ProjectedEdge2D& edge) const {
    const auto edges = session.ListEdges(edge.bodyId);
    for (const auto& er : edges) {
        if (er.id == edge.edgeId) {
            edge.valid = ProjectCurve(session, er, edge);
            edge.isConstruction = true;
            return edge.valid;
        }
    }
    edge.valid = false;
    return false;
}

bool FaceSketch::UpdateFromSession(
    const document::ICommandSession& session,
    std::string* errorOut) {
    if (!anchored_) {
        if (errorOut) *errorOut = "FaceSketch is not anchored to a planar face";
        return false;
    }
    const auto pRes = session.GetFacePlane(parentBodyId_, parentFaceId_);
    if (!pRes) {
        if (errorOut) *errorOut = pRes.error;
        return false;
    }
    plane_ = pRes.value;

    bool allValid = true;
    for (auto& pe : projectedEdges_) {
        if (!RecomputeProjectedEdge(session, pe)) {
            allValid = false;
        }
    }
    if (!allValid && errorOut) {
        *errorOut = "One or more projected edges could not be re-resolved via TNaming";
    }
    return allValid;
}

bool FaceSketch::ProjectEdge(
    const document::ICommandSession& session,
    std::string_view bodyId,
    std::string_view edgeId,
    std::string* errorOut) {
    ProjectedEdge2D pe;
    pe.bodyId = std::string(bodyId);
    pe.edgeId = std::string(edgeId);
    pe.isConstruction = true;
    if (!RecomputeProjectedEdge(session, pe)) {
        if (errorOut) {
            *errorOut = "ProjectEdge: edge ID not found via TNaming: '" + std::string(edgeId) + "'";
        }
        return false;
    }
    for (auto& existing : projectedEdges_) {
        if (existing.bodyId == pe.bodyId && existing.edgeId == pe.edgeId) {
            existing = pe;
            return true;
        }
    }
    projectedEdges_.push_back(std::move(pe));
    return true;
}

int FaceSketch::ProjectFaceBoundary(
    const document::ICommandSession& session,
    std::string_view bodyId,
    std::string_view faceId) {
    const auto pRes = session.GetFacePlane(bodyId, faceId);
    if (!pRes) {
        return 0;
    }
    const kernel::Vec3 n = Normalize(pRes.value.normal, {0.0, 0.0, 1.0});
    const auto edges = session.ListEdges(bodyId);
    int projected = 0;
    for (const auto& er : edges) {
        const kernel::Vec3 d{
            er.info.midpoint.x - pRes.value.origin.x,
            er.info.midpoint.y - pRes.value.origin.y,
            er.info.midpoint.z - pRes.value.origin.z,
        };
        if (std::abs(Dot(d, n)) < 0.05) {
            if (ProjectEdge(session, bodyId, er.id)) {
                ++projected;
            }
        }
    }
    return projected;
}

void FaceSketch::AddLine(const kernel::Vec2& start, const kernel::Vec2& end, bool isConstruction) {
    segments_.push_back({start, end, isConstruction});
}

void FaceSketch::AddCircle(const kernel::Vec2& center, double radius, bool isConstruction) {
    circles_.push_back({center, radius, isConstruction});
}

void FaceSketch::AddRectangularPattern(
    const SketchSegment2D& seed,
    int cols,
    int rows,
    double spacingU,
    double spacingV) {
    for (int r = 0; r < std::max(1, rows); ++r) {
        for (int c = 0; c < std::max(1, cols); ++c) {
            if (r == 0 && c == 0) {
                continue;
            }
            const double du = spacingU * static_cast<double>(c);
            const double dv = spacingV * static_cast<double>(r);
            segments_.push_back({
                {seed.start.u + du, seed.start.v + dv},
                {seed.end.u + du, seed.end.v + dv},
                seed.isConstruction,
            });
        }
    }
}

void FaceSketch::AddCircularPattern(
    const kernel::Vec2& center,
    const SketchSegment2D& seed,
    int count,
    double totalAngleDegrees) {
    if (count < 2) {
        return;
    }
    const double stepDeg = (std::abs(totalAngleDegrees - 360.0) < 1.0e-6)
                               ? (360.0 / static_cast<double>(count))
                               : (totalAngleDegrees / static_cast<double>(count - 1));
    auto rot = [&](const kernel::Vec2& p, double rad) -> kernel::Vec2 {
        const double dx = p.u - center.u;
        const double dy = p.v - center.v;
        return {
            center.u + dx * std::cos(rad) - dy * std::sin(rad),
            center.v + dx * std::sin(rad) + dy * std::cos(rad),
        };
    };
    for (int i = 1; i < count; ++i) {
        const double rad = stepDeg * static_cast<double>(i) * (kPi / 180.0);
        segments_.push_back({rot(seed.start, rad), rot(seed.end, rad), seed.isConstruction});
    }
}

SolveResult FaceSketch::Solve() const {
    SketchSolver solver;
    const EntityId wp = solver.AddWorkplane(plane_.origin, plane_.xDir, YDir());

    // Projected geometry follows the part, so every point of it is fixed.
    const auto addFixedPoint = [&](const kernel::Vec2& p) {
        const EntityId id = solver.AddPoint2D(wp, p.u, p.v);
        solver.AddFixedPoint(id, wp);
        return id;
    };
    for (const auto& pe : projectedEdges_) {
        if (!pe.valid) {
            continue;
        }
        switch (pe.kind) {
        case ProjectedCurveKind::Line: {
            const EntityId a = addFixedPoint(pe.start);
            solver.AddLine2D(wp, a, addFixedPoint(pe.end), true);
            break;
        }
        case ProjectedCurveKind::Circle: {
            const EntityId circle = solver.AddCircle2D(wp, addFixedPoint(pe.center), pe.radius, true);
            solver.AddDiameter(circle, 2.0 * pe.radius, wp);
            break;
        }
        case ProjectedCurveKind::Arc:
        case ProjectedCurveKind::Polyline:
            // The solver may count an arc with three fixed points as over-constrained, so
            // only the points that other geometry can attach to go in.
            if (pe.kind == ProjectedCurveKind::Arc) {
                addFixedPoint(pe.center);
            }
            addFixedPoint(pe.start);
            addFixedPoint(pe.end);
            break;
        case ProjectedCurveKind::Point:
            addFixedPoint(pe.start);
            break;
        }
    }

    for (const auto& seg : segments_) {
        const EntityId a = solver.AddPoint2D(wp, seg.start.u, seg.start.v);
        const EntityId b = solver.AddPoint2D(wp, seg.end.u, seg.end.v);
        solver.AddLine2D(wp, a, b, seg.isConstruction);
    }

    for (const auto& c : circles_) {
        const EntityId ctr = solver.AddPoint2D(wp, c.center.u, c.center.v);
        solver.AddCircle2D(wp, ctr, c.radius, c.isConstruction);
    }

    return solver.Solve();
}

AutoConstraintInference FaceSketch::InferAutoConstraints(
    const kernel::Vec2& start,
    const kernel::Vec2& end,
    double snapTol) const {
    AutoConstraintInference out;
    out.snappedStart = start;
    out.snappedEnd = end;

    // 1. Concentric inference: start near an existing circle center
    for (const auto& c : circles_) {
        if (Dist2D(start, c.center) <= snapTol) {
            out.kind = InferredConstraintKind::Concentric;
            out.snappedStart = c.center;
            out.label = "Concentric";
            return out;
        }
    }

    // 2. Tangent inference: segment near circle circumference and roughly perpendicular to radius
    for (const auto& c : circles_) {
        const double dLine = PointToSegmentDistance(c.center, start, end);
        if (std::abs(dLine - c.radius) <= snapTol) {
            out.kind = InferredConstraintKind::Tangent;
            out.label = "Tangent";
            return out;
        }
    }

    // 3. Horizontal / Vertical inference
    const double du = std::abs(end.u - start.u);
    const double dv = std::abs(end.v - start.v);
    if (dv <= snapTol && du > snapTol) {
        out.kind = InferredConstraintKind::Horizontal;
        out.snappedEnd = {end.u, start.v};
        out.label = "Horizontal";
        return out;
    }
    if (du <= snapTol && dv > snapTol) {
        out.kind = InferredConstraintKind::Vertical;
        out.snappedEnd = {start.u, end.v};
        out.label = "Vertical";
        return out;
    }

    return out;
}

} // namespace spark3d::sketch
