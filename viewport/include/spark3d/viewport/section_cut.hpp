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

/// A cut through the middle of all bodies.
[[nodiscard]] SectionCut MiddleCut(const document::ICommandSession& session, SectionCut::Base base);
/// The smallest and the largest offset at which this cut still touches the bodies.
[[nodiscard]] std::pair<double, double> ReachOf(const document::ICommandSession& session, const SectionCut& cut);
/// A cut just below a flat face. Empty when the item is none.
[[nodiscard]] std::optional<SectionCut> CutBelow(const document::ICommandSession& session, const SelectionInfo& face);

} // namespace spark3d::viewport
