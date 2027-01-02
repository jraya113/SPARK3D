#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <optional>
#include <string>
#include <vector>

// A size of a hole that says all about it: its depth, counterbore, countersink and thread. See Size::wholeHole.
namespace spark3d::mbd {

/// What follows the diameter of the hole: first the rest of its line, such as " THRU", then one text for each further line.
[[nodiscard]] std::vector<std::string> HoleLines(const drawing::Hole& hole, double unit, drawing::DimensionStandard standard);

/// The same on one line, as files have it
[[nodiscard]] std::string HoleLine(const drawing::Hole& hole, double unit, drawing::DimensionStandard standard);

/// The holes of the same body that are like this one, each by its narrowest wall, and without the hole itself.
[[nodiscard]] std::vector<Reference> EqualHoles(const Reference& wall, const PartFeatures& part);

/// The same annotation, but a callout that says all about a hole is only about those other holes that still are like it. They
/// stay in the annotation that is saved, and come back when they are equal again.
[[nodiscard]] Annotation OnEqualHoles(Annotation annotation, const PartFeatures& part);

/// Where the arrow of a callout that says all about a hole points: at the outer rim of its counterbore or countersink, on
/// the side of `at`. Nothing for a hole without one.
[[nodiscard]] std::optional<Vec3> RimOfHole(const Annotation& annotation, const Vec3& at, const PartFeatures& part);

/// All faces of a hole, also the flat ones at its steps and its bottom. Empty for a face that is no wall of a hole.
[[nodiscard]] std::vector<Reference> FacesOfHole(const Reference& wall, const PartFeatures& part);

/// The wall of the counterbore or the side of the countersink. Nothing when the hole has none.
[[nodiscard]] std::optional<Reference> StepOfHole(const Reference& wall, Feature::Shape shape, const PartFeatures& part);

} // namespace spark3d::mbd
