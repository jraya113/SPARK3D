#pragma once

#include "spark3d/document/datums.hpp"
#include "spark3d/sketch/parametric_sketch.hpp"

#include <string>
#include <vector>

namespace spark3d::sketch {

class SketchEditor;

/// What a plane, an axis or a point of the model is in a sketch. A plane gives the line where it crosses the
/// plane of the sketch. An axis gives a line, or a point when it stands upright on the sketch.
struct ProjectedDatum {
    enum class Trace { None, Line, Point };

    std::string id; // As in Datum
    std::string name;
    document::DatumKind kind = document::DatumKind::Plane;
    bool shown = false; // In the 3D view
    Trace trace = Trace::None;
    kernel::Vec2 at{};  // The point, or the place on the line that is closest to the origin of the sketch
    kernel::Vec2 way{}; // Along the line, 1 long
    /// The sketch lies on a plane of the origin, and this is one of its own axes or its origin. They never part.
    bool isOwn = false;
    std::string problem; // Why there is nothing to project
};

/// The origin, and the work features that come before `sketch`, on the plane of `sketch`. A new sketch has no ID
/// and comes after all of them.
[[nodiscard]] std::vector<ProjectedDatum> ProjectDatums(const document::ICommandSession& session, const document::FeatureNode& sketch);

/// Moves everything that was projected to where it is in the model now. Returns the names of what is not there any more.
[[nodiscard]] std::vector<std::string> RefreshProjections(SketchEditor& editor, const std::vector<ProjectedEdge2D>& edges,
                                                          const std::vector<ProjectedDatum>& datums);

} // namespace spark3d::sketch
