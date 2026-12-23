#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The planes, axes and points that a model is built on: those of the origin, and the work
/// features.
enum class DatumKind {
    Plane,
    Axis,
    Point,
};

struct Datum {
    std::string id; // One of the origin, such as "origin/xz", or the ID of a work feature
    std::string name;
    DatumKind kind = DatumKind::Plane;
    kernel::Plane3 place{}; // An axis runs along the normal
    bool shown = false;

    friend bool operator==(const Datum& a, const Datum& b);
};

/// The record of a document that keeps which of them are shown.
inline constexpr std::string_view kDatumsRecord = "datums";

/// The three planes in the order of StandardPlane, the three axes, the center point, and then the work
/// planes, work axes and work points that can be placed.
[[nodiscard]] std::vector<Datum> ListDatums(const ICommandSession& session);

[[nodiscard]] bool IsWorkFeature(FeatureType type);

/// Whether something with this ID is shown. The axes, the center point and the work features are, until
/// someone hides them. The planes of the origin are not.
[[nodiscard]] bool IsDatumShown(const ICommandSession& session, std::string_view id);
/// Shows or hides them, in one undo step.
CommandResult ShowDatums(ICommandSession& session, const std::vector<std::string>& ids, bool shown);

/// The number of a plane of the origin in StandardPlane, or -1.
[[nodiscard]] int OriginPlaneOf(std::string_view datumId);
/// The ID of a plane of the origin by its number in StandardPlane.
[[nodiscard]] std::string OriginPlaneId(int standardPlane);

/// Puts a new sketch on a plane. False when there is no such plane.
bool PlaceOnDatum(FeatureNode& sketch, const ICommandSession& session, std::string_view datumId);

} // namespace spark3d::document
