#include "spark3d/viewport/section_cut.hpp"

#include <algorithm>
#include <cmath>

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

SectionCut MiddleCut(const document::ICommandSession& session, SectionCut::Base base) {
    SectionCut cut;
    cut.base = base;
    const auto along = [&cut](const kernel::Vec3& p) {
        const auto axis = cut.Axis();
        return p.x * axis.x + p.y * axis.y + p.z * axis.z;
    };
    double low = 0.0;
    double high = 0.0;
    bool first = true;
    for (const auto& body : session.ListBodies()) {
        low = first ? along(body.bounds.min) : std::min(low, along(body.bounds.min));
        high = first ? along(body.bounds.max) : std::max(high, along(body.bounds.max));
        first = false;
    }
    cut.offset = 0.5 * (low + high);
    return cut;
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

} // namespace spark3d::viewport
