#include "spark3d/viewport/section_cut.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::viewport {

kernel::Vec3 SectionCut::Axis() const {
    switch (base) {
    case Base::Side:
        return {1.0, 0.0, 0.0};
    case Base::Front:
        return {0.0, 1.0, 0.0};
    case Base::Top:
        return {0.0, 0.0, 1.0};
    case Base::Face:
        break;
    }
    return face.normal;
}

kernel::Plane3 SectionCut::Plane() const {
    const kernel::Vec3 axis = Axis();
    const kernel::Vec3 from = base == Base::Face ? face.origin : kernel::Vec3{};
    // The front is on the side of negative Y.
    const double side = (base == Base::Front) == flipped ? 1.0 : -1.0;
    kernel::Plane3 plane;
    plane.origin = {from.x + offset * axis.x, from.y + offset * axis.y, from.z + offset * axis.z};
    plane.normal = {side * axis.x, side * axis.y, side * axis.z};
    plane.xDir = base == Base::Face ? face.xDir : base == Base::Side ? kernel::Vec3{0.0, 1.0, 0.0}
                                                                     : kernel::Vec3{1.0, 0.0, 0.0};
    return plane;
}

SectionCut MiddleCut(const document::ICommandSession& session, SectionCut::Base base, const std::optional<kernel::BoundingBox>& others) {
    SectionCut cut;
    cut.base = base;
    const auto [low, high] = ReachOf(session, cut, others);
    cut.offset = 0.5 * (low + high);
    return cut;
}

std::pair<double, double> ReachOf(const document::ICommandSession& session, const SectionCut& cut, const std::optional<kernel::BoundingBox>& others) {
    const kernel::Vec3 axis = cut.Axis();
    const kernel::Vec3 from = cut.base == SectionCut::Base::Face ? cut.face.origin : kernel::Vec3{};
    double low = 0.0;
    double high = 0.0;
    bool first = true;
    const auto add = [&](const kernel::BoundingBox& box) {
        const kernel::Vec3& lowest = box.min;
        const kernel::Vec3& highest = box.max;
        // The corners of the box that lie farthest along the axis, and farthest against it
        const auto end = [&](bool upper) {
            return axis.x * ((axis.x > 0.0) == upper ? highest.x : lowest.x) +
                   axis.y * ((axis.y > 0.0) == upper ? highest.y : lowest.y) +
                   axis.z * ((axis.z > 0.0) == upper ? highest.z : lowest.z) - (axis.x * from.x + axis.y * from.y + axis.z * from.z);
        };
        low = first ? end(false) : std::min(low, end(false));
        high = first ? end(true) : std::max(high, end(true));
        first = false;
    };
    for (const auto& body : session.ListBodies()) {
        add(body.bounds);
    }
    if (others) {
        add(*others);
    }
    return {low, high};
}

std::optional<SectionCut> CutBelow(const document::ICommandSession& session, const SelectionInfo& face) {
    if (face.kind != SelectionKind::Face) {
        return std::nullopt;
    }
    const auto plane = session.GetFacePlane(face.bodyId, face.subId);
    const auto box = session.GetBodyBoundingBox(face.bodyId);
    if (!plane || !box) {
        return std::nullopt;
    }
    SectionCut cut;
    cut.base = SectionCut::Base::Face;
    cut.face = plane.value;
    const auto& n = plane.value.normal;
    const double deep =
        std::abs(n.x) * box.value.SizeX() + std::abs(n.y) * box.value.SizeY() + std::abs(n.z) * box.value.SizeZ();
    cut.offset = -std::round(0.25 * deep * 10.0) / 10.0;
    return cut;
}

kernel::Plane3 MovedAlong(const kernel::Plane3& plane, double mm) {
    kernel::Plane3 moved = plane;
    moved.origin = {plane.origin.x + mm * plane.normal.x, plane.origin.y + mm * plane.normal.y, plane.origin.z + mm * plane.normal.z};
    return moved;
}

kernel::Plane3 TurnedAbout(const kernel::Plane3& plane, SectionGrip knob, double degrees) {
    const auto& [o, n, x] = plane;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    const double angle = degrees * std::numbers::pi / 180.0;
    const auto mix = [angle](const kernel::Vec3& a, const kernel::Vec3& b) { // Turns a towards b
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        return kernel::Vec3{c * a.x + s * b.x, c * a.y + s * b.y, c * a.z + s * b.z};
    };
    kernel::Plane3 turned = plane;
    if (knob == SectionGrip::TurnAlong) {
        turned.normal = mix(n, {-y.x, -y.y, -y.z});
    } else if (knob == SectionGrip::TurnAcross) {
        turned.normal = mix(n, x);
        turned.xDir = mix(x, {-n.x, -n.y, -n.z});
    }
    return turned;
}

kernel::Plane3 CenteredAt(const kernel::Plane3& plane, const kernel::Vec3& point) {
    const auto& [o, n, x] = plane;
    const double away = (point.x - o.x) * n.x + (point.y - o.y) * n.y + (point.z - o.z) * n.z;
    kernel::Plane3 centered = plane;
    centered.origin = {point.x - away * n.x, point.y - away * n.y, point.z - away * n.z};
    return centered;
}

} // namespace spark3d::viewport
