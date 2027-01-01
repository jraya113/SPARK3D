#include "hole_walls.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::document::hole_walls {

using namespace support;

std::optional<HeadSeat> SeatAt(const Body& body, const Wall& wall, const Vec3& up) {
    std::vector<int> ring{wall.index};
    std::set<int> seen{wall.index};
    for (int step = 0; step < 3; ++step) {
        std::vector<int> next;
        for (const int face : ring) {
            for (const int beside : kernel::NeighborFaces(body.shape, face)) {
                if (!seen.insert(beside).second) {
                    continue;
                }
                const auto known = std::find_if(body.faces.begin(), body.faces.end(), [&](const auto& f) { return f.currentIndex == beside; });
                if (known == body.faces.end()) {
                    continue;
                }
                const auto& info = known->info;
                if (info.surfaceType == kernel::FaceSurfaceType::Plane) {
                    if (Dot(info.normal, up) > 1.0 - kStraight && Dot(info.centroid - wall.origin, up) > 0.0) {
                        HeadSeat seat{known->id, wall.radius};
                        for (const auto& edge : KernelAdapter::EnumerateEdges(body.shape)) {
                            const Vec3 off = edge.center - wall.origin;
                            const bool isAround = edge.radius > 0.0 && Length(off - up * Dot(off, up)) < kOffAxis &&
                                                  std::abs(Dot(edge.center - info.centroid, up)) < 1.0e-3;
                            // A counterbore ends at a wall further out, which is no part of the seat.
                            if (isAround && step > 0) {
                                seat.rim = seat.rim > wall.radius ? std::min(seat.rim, edge.radius) : edge.radius;
                            }
                        }
                        return seat;
                    }
                } else if (info.surfaceType == kernel::FaceSurfaceType::Cone || info.surfaceType == kernel::FaceSurfaceType::Torus) {
                    next.push_back(beside);
                }
            }
        }
        ring = std::move(next);
    }
    return std::nullopt;
}

std::vector<Wall> WallsOf(const std::vector<Body>& bodies) {
    std::vector<Wall> out;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (const auto& face : bodies[b].faces) {
            if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder || !kernel::IsHoleWall(bodies[b].shape, face.currentIndex)) {
                continue;
            }
            const auto round = kernel::DescribeCylinderFace(bodies[b].shape, face.currentIndex);
            if (!round || round.value.radius < 1.0 || round.value.radius > 25.0) {
                continue;
            }
            // Less than half around is a rounded corner. Two halves count as one.
            const double full = 2.0 * std::numbers::pi * round.value.radius * round.value.length;
            if (face.info.area < 0.45 * full) {
                continue;
            }
            Wall wall{b, face.id, face.currentIndex, {}, UnitOr(round.value.axis.direction, {0, 0, 1}), round.value.radius, round.value.length};
            wall.origin = round.value.axis.origin + wall.way * (0.5 * wall.length);
            const bool isKnown = std::any_of(out.begin(), out.end(), [&](const Wall& w) {
                const Vec3 off = wall.origin - w.origin;
                return w.body == b && std::abs(w.radius - wall.radius) < 1.0e-3 && Length(off) < 1.0e-3;
            });
            if (!isKnown) {
                out.push_back(std::move(wall));
            }
        }
    }
    return out;
}

bool IsOccupied(const std::vector<Body>& all, const Vec3& at, const Vec3& way, double from, double to, double radius) {
    const auto core = KernelAdapter::MakeCylinder(0.5 * radius, to - from, {at + way * from, way});
    if (!core) {
        return false;
    }
    const auto box = KernelAdapter::ComputeBoundingBox(core.value);
    for (const auto& body : all) {
        const auto& b = body.bounds;
        if (box && (b.min.x > box.value.max.x || b.max.x < box.value.min.x || b.min.y > box.value.max.y || b.max.y < box.value.min.y ||
                    b.min.z > box.value.max.z || b.max.z < box.value.min.z)) {
            continue;
        }
        const auto shared = KernelAdapter::Boolean(body.shape, core.value, kernel::BooleanOp::Common);
        if (shared && Volume(shared.value) > 0.02 * radius * radius * (to - from)) {
            return true;
        }
    }
    return false;
}

std::vector<Span> SpansUnder(const Shape& body, const Axis3& way, double diameter) {
    const double reach = kernel::ReachAlong(body, way.origin, way.direction);
    if (reach <= kTolerance) {
        return {};
    }
    const auto drill = KernelAdapter::MakeCylinder(0.5 * diameter, reach + 1.0, way);
    if (!drill) {
        return {};
    }
    const auto core = KernelAdapter::Boolean(body, drill.value, kernel::BooleanOp::Common);
    if (!core || Volume(core.value) <= kTolerance) {
        return {};
    }
    std::vector<Span> out;
    for (const auto& [from, to] : kernel::StretchesAlong(core.value, way.origin, way.direction)) {
        out.push_back({from, to});
    }
    return out;
}

} // namespace spark3d::document::hole_walls
