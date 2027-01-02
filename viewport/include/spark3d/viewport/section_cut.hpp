#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <optional>
#include <utility>

namespace spark3d::viewport {

/// The plane of a section view as the user sets it up: an origin plane or a flat face, moved by
/// an offset. The half that faces the usual viewer is left out.
struct SectionCut {
    enum class Base { Side,
                      Front,
                      Top,
                      Face }; // The first three as in document::StandardPlane

    Base base = Base::Front;
    kernel::Plane3 face{};
    double offset = 0.0; // From the origin for the origin planes, outward for a face
    bool flipped = false;

    /// The direction in which a larger offset moves the plane.
    [[nodiscard]] kernel::Vec3 Axis() const;
    /// For ModelScene::SetSection.
    [[nodiscard]] kernel::Plane3 Plane() const;
};

/// A cut through the middle of all bodies. `others` is the box of what the view shows beside them, such as a building.
[[nodiscard]] SectionCut MiddleCut(const document::ICommandSession& session, SectionCut::Base base, const std::optional<kernel::BoundingBox>& others = {});
/// The smallest and the largest offset at which this cut still touches the bodies or the others.
[[nodiscard]] std::pair<double, double> ReachOf(const document::ICommandSession& session, const SectionCut& cut, const std::optional<kernel::BoundingBox>& others = {});
/// A cut just below a flat face. Empty when the item is none.
[[nodiscard]] std::optional<SectionCut> CutBelow(const document::ICommandSession& session, const SelectionInfo& face);

/// This plane, moved by `mm` along its normal.
[[nodiscard]] kernel::Plane3 MovedAlong(const kernel::Plane3& plane, double mm);
/// This plane, turned about its origin by one of the two knobs of the section handle.
[[nodiscard]] kernel::Plane3 TurnedAbout(const kernel::Plane3& plane, SectionGrip knob, double degrees);
/// This plane with its origin as close to `point` as it can be.
[[nodiscard]] kernel::Plane3 CenteredAt(const kernel::Plane3& plane, const kernel::Vec3& point);

} // namespace spark3d::viewport
