#pragma once

#include "hidden_edges.hpp"
#include "spark3d/bim/building_view.hpp"

#include <optional>
#include <string>
#include <vector>

/// How the parts of a building lie in a view
namespace spark3d::bim {

/// Turns the building so that x and y lie on the sheet and z points to the viewer
class ViewTurn {
public:
    explicit ViewTurn(const ViewOfBuilding& view);

    [[nodiscard]] Vec3 At(const Vec3& p) const;
    [[nodiscard]] Point2 OnSheet(const Vec3& p) const;
    [[nodiscard]] ElementMesh Mesh(ElementMesh mesh) const;
    [[nodiscard]] bool IsUpright() const { return isUpright_; } // A section or an elevation

private:
    Vec3 right_{1.0, 0.0, 0.0};
    Vec3 up_{0.0, 1.0, 0.0};
    Vec3 toward_{0.0, 0.0, 1.0};
    bool isUpright_ = false;
    bool isMirrored_ = false; // Ceilings
};

/// The shape that drawings show: doors and windows get a frame, and windows a pane. A door is open in plans.
[[nodiscard]] ElementMesh DrawnShape(const IfcElement& part, bool isPlan);

/// Between two layers of a part that is cut, or on its outside
struct LayerLine {
    Point2 at{};
    Point2 way{};
};
/// One line more than the type has layers, or nothing. `plane`: the height of the cut towards the viewer
[[nodiscard]] std::vector<LayerLine> LayerLinesOf(const IfcElement& part, const std::vector<TypeLayer>& layers, const ViewTurn& turn, double plane);

/// What lies on the same side of the line as `inside`. The pieces of one loop stay connected by lines of no width.
[[nodiscard]] std::vector<Loop> BesideLine(const std::vector<Loop>& loops, const LayerLine& line, const Point2& inside);

[[nodiscard]] std::vector<ViewHold> HoldsOf(const IfcElement& part, const ViewTurn& turn);

/// What the symbols of a view need to know
struct ViewFacts {
    const IfcDocument& building;
    const ViewOfBuilding& view;
    const ViewTurn& turn;
    double plane = 0.0;
    std::vector<const IfcElement*> parts; // That the view shows
};
/// Adds door swings, stair arrows, names of rooms, marks, axes and levels.
void AddSymbols(const ViewFacts& facts, BuildingPicture& picture);

} // namespace spark3d::bim
