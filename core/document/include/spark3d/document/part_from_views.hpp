#pragma once

#include "spark3d/document/document_types.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::document {

/// Which side of a part a drawn view shows. The front looks along the second axis of the model.
enum class DrawnSide { None, Front, Back, Top, Bottom, Left, Right };

/// Lines of a sketch that hang together or lie within each other, as one view of a drawing.
struct DrawnView {
    std::vector<int> curves; // Their IDs
    kernel::Vec2 min{};
    kernel::Vec2 max{};
    DrawnSide side = DrawnSide::None;

    [[nodiscard]] double Width() const { return max.u - min.u; }
    [[nodiscard]] double Height() const { return max.v - min.v; }
};

/// The views in a sketch, from left to right. Their places beside each other say which side each one shows:
/// in the third angle projection of ASME the top view stands above the front view, in the first angle
/// projection of ISO below it. A view that stands in line with the front but has another size gets its side
/// too, so that PartFromViews tells about the sizes instead of the view being left out.
[[nodiscard]] std::vector<DrawnView> FindDrawnViews(const SketchData& sketch, bool firstAngle);

/// Whether a rectangle goes around everything else in the sketch, and there are several groups of lines in it.
/// It is most likely the border of a sheet and no edge of the part.
[[nodiscard]] bool HasSheetBorder(const SketchData& sketch);

/// What a closed line inside of a view stands for.
enum class InnerLoops { CirclesAreHoles, AllAreHoles, NoneAreHoles };

struct ViewsToPart {
    std::vector<DrawnView> views; // Those without a side are left out
    InnerLoops inner = InnerLoops::CirclesAreHoles;
    double depth = 0.0; // For the direction that no view shows
};

/// The features that make the part: a sketch for each view, where it belongs, and an extrusion of each that
/// keeps only what all views have in common. The first extrusion makes a new body. `isTaken` says which
/// feature and body IDs are in use.
[[nodiscard]] kernel::Result<std::vector<FeatureNode>> PartFromViews(
    const SketchData& sketch, const ViewsToPart& wanted, const std::function<bool(const std::string&)>& isTaken);

} // namespace spark3d::document
