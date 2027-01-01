#pragma once

#include "pick_shapes.hpp"
#include "screen_select.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gp_Trsf.hxx>

#include <optional>
#include <vector>

namespace spark3d::viewport {

/// Where a box is in the window, when its corners are enough to tell.
[[nodiscard]] std::optional<select::Fit> FitOfBox(const Box& box, const gp_Trsf* move, const select::View& view,
                                                  const select::Window& window);
/// The lines of a sketch, as parts that can be picked.
[[nodiscard]] std::vector<PickPart> LinesOf(const SketchGeometry& sketch);

/// Finds where faces and edges are on the screen.
class PartFitter {
public:
    /// Where the triangles of a face or the line of an edge are in the window. See select::FitOf.
    [[nodiscard]] select::Fit FitOfPart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                        const select::Window& window, bool touching);
    /// The same for all parts together, such as the faces of a body.
    [[nodiscard]] select::Fit FitOfParts(const std::vector<PickPart>& parts, const gp_Trsf* move, const select::View& view,
                                         const select::Window& window, bool touching);
    /// How far beside the lines of a sketch or an edge a point of the screen is, and how deep they are there.
    [[nodiscard]] std::optional<select::Beside> BesidePart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                                           double x, double y);
    [[nodiscard]] std::optional<select::Beside> BesideSketch(const SketchGeometry& sketch, const select::View& view, double x, double y);

private:
    std::vector<select::Seen> scratch_; // The points of one face or edge on their way to the screen
};

} // namespace spark3d::viewport
