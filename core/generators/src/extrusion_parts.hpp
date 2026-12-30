#pragma once

#include "part_shapes.hpp"

#include <vector>

// What goes with T-slot and V-slot aluminum, in mm. Nuts stand on Z = 0 with their neck up, brackets
// and plates stand on Z = 0, and what runs along an extrusion goes up from Z = 0 like the extrusion.
namespace spark3d::generators::extrusions {

using parts::Made;

struct SlotNut {
    double neck = 0.0; // Width, a little less than that of the slot
    double width = 0.0;
    double length = 0.0;
    double body = 0.0;   // Height under the neck
    double height = 0.0; // With the neck
    double thread = 0.0; // Diameter
};
/// Goes into the slot from the front and turns.
[[nodiscard]] Made TurnNut(const SlotNut& nut);
/// Goes in from the end of the extrusion, with the hole in its middle.
[[nodiscard]] Made SlideNut(const SlotNut& nut);
/// Rolls in from the front. A ball at one end holds it.
[[nodiscard]] Made RollNut(const SlotNut& nut);
/// A turning head with a stud that goes up.
[[nodiscard]] Made SlotBolt(const SlotNut& head, double length);

/// Two walls at a right angle and two ribs. One stands on Z = 0, the other one along X = 0.
struct Corner {
    double size = 0.0; // Of both walls
    double width = 0.0;
    double wall = 0.0;
    double hole = 0.0; // 0 for none
    double rib = 0.0;  // Thickness, or 0 for a plain angle
    int holes = 1;     // In each wall
};
[[nodiscard]] Made CornerBracket(const Corner& corner);
/// Joins three extrusions at a corner.
[[nodiscard]] Made CubeCorner(double size, double bore, double counterbore);
/// An L of two bars that lie in the slots, with a set screw in each.
[[nodiscard]] Made InsideCorner(double width, double thickness, double leg, double thread);

/// Equal squares side by side, each with a hole. `cells` are their places.
struct Cell {
    int x = 0;
    int y = 0;
};
[[nodiscard]] Made JoiningPlate(const std::vector<Cell>& cells, double cell, double thickness, double hole);

/// Covers the end of an extrusion of columns x rows cells. Its pins go into the bores.
[[nodiscard]] Made EndCap(int columns, int rows, double cell, double thickness, double pin);
/// A strip that closes a slot.
[[nodiscard]] Made SlotCover(double slot, double depth, double length);

[[nodiscard]] Made LevelingFoot(double base, double thread, double length);
[[nodiscard]] Made Caster(double wheel, double width, double height, double plate, double bolts, double hole);
[[nodiscard]] Made Hinge(double size, double thickness, double hole);
[[nodiscard]] Made Handle(double holes, double height, double thread);

/// A wheel for V-slots. Its axis is Z.
[[nodiscard]] Made VWheel(double outer, double width, double bore, double flat);
[[nodiscard]] Made EccentricSpacer(double height);

} // namespace spark3d::generators::extrusions
