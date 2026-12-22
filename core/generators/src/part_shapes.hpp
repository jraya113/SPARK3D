#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::generators::parts {

using Made = kernel::Result<kernel::Shape>;

/// Passes the first failure on.
[[nodiscard]] Made Combine(const Made& a, const Made& b, kernel::BooleanOp op);

/// A regular prism from Z = `from` upwards.
[[nodiscard]] Made Prism(int sides, double acrossFlats, double from, double height);
[[nodiscard]] Made Hexagon(double acrossFlats, double from, double height);

/// A prism whose corners are turned off at 30 degrees, at the top and with `bothEnds` below too.
[[nodiscard]] Made ChamferedPrism(int sides, double acrossFlats, double height, bool bothEnds);
[[nodiscard]] Made ChamferedHexagon(double acrossFlats, double height, bool bothEnds);

// The parts of the library. All lengths are in mm. Heads bear on Z = 0 with the shank below it,
// countersunk heads and everything without a head start at Z = 0 and go down. Nuts, washers and
// rings stand on Z = 0. Threads are not modeled: a thread is as wide as its outer diameter.

struct Drive {
    enum class Kind { None, Hex, Slot, Cross } kind = Kind::None;
    double size = 0.0;  // Across the flats, or the width of the slot, or of the whole cross
    double depth = 0.0;
};

/// A hexagon head. `flange` is the diameter of the collar under it, or 0.
[[nodiscard]] Made HexScrew(double diameter, double pitch, double length, double acrossFlats, double height,
                            double flange = 0.0, double rim = 0.0);
/// A round head: a plain cylinder with `edge` 0, a pan head with a rounded edge, or a dome that ends
/// in a flat of the diameter `flat`.
enum class HeadForm { Cylinder, Pan, Dome };
[[nodiscard]] Made RoundScrew(double diameter, double pitch, double length, double headDiameter, double height,
                              HeadForm form, const Drive& drive);
/// The head is flush with Z = 0 and `angle` degrees wide.
[[nodiscard]] Made SunkScrew(double diameter, double pitch, double length, double headDiameter, double angle,
                             const Drive& drive);
enum class SetPoint { Flat, Cone, Dog, Cup };
/// `point` is the diameter of the flat, of the tip, or of the hollow of a cup.
[[nodiscard]] Made SetScrew(double diameter, double pitch, double length, SetPoint form, double point, double dog,
                            const Drive& drive);
/// `length` is that of the shoulder.
[[nodiscard]] Made ShoulderScrew(double shoulder, double length, double headDiameter, double height, double key,
                                 double thread, double pitch, double threadLength);
[[nodiscard]] Made CarriageBolt(double diameter, double pitch, double length, double headDiameter, double height,
                                double square, double squareHeight);
[[nodiscard]] Made LagScrew(double diameter, double length, double acrossFlats, double height);
[[nodiscard]] Made EyeBolt(double diameter, double pitch, double length, double collar, double outer, double inner,
                           double collarHeight, double height);
[[nodiscard]] Made ThreadedRod(double diameter, double pitch, double length);

/// Four or six sides.
[[nodiscard]] Made PlainNut(int sides, double diameter, double acrossFlats, double height);
[[nodiscard]] Made LockNut(double diameter, double acrossFlats, double height);
[[nodiscard]] Made CastleNut(double diameter, double acrossFlats, double height, double slotFloor, double slot);
[[nodiscard]] Made FlangeNut(double diameter, double acrossFlats, double height, double flange, double rim);
[[nodiscard]] Made DomeNut(double diameter, double acrossFlats, double height, double hexHeight, double dome,
                           double depth);
[[nodiscard]] Made WingNut(double diameter, double foot, double top, double span, double height, double bossHeight,
                           double thickness);

[[nodiscard]] Made FlatWasher(double inner, double outer, double thickness);
[[nodiscard]] Made SpringWasher(double inner, double width, double thickness);
/// `height` is that of the thick side, and the slope runs along Y.
[[nodiscard]] Made TaperWasher(double inner, double width, double depth, double height, double slope);

[[nodiscard]] Made DowelPin(double diameter, double length, double chamfer);
/// `diameter` is at the top, or at the lower end for a pin that is named by its small end.
[[nodiscard]] Made TaperPin(double top, double bottom, double length);
[[nodiscard]] Made SlottedPin(double diameter, double wall, double length);
[[nodiscard]] Made CoiledPin(double diameter, double sheet, double length);
/// Without a head where `head` is 0. `hole` 0 leaves the cotter hole out; `fromEnd` is where its
/// middle is.
[[nodiscard]] Made ClevisPin(double diameter, double length, double head, double headHeight, double hole,
                             double fromEnd, double chamfer);
/// `wire` is the diameter of both legs together.
[[nodiscard]] Made CotterPin(double wire, double length, double eyeWidth, double eyeLength, double extra);

[[nodiscard]] Made ShaftRing(double inner, double thickness, double lug, double width, double hole);
[[nodiscard]] Made BoreRing(double outer, double thickness, double lug, double width, double hole);
[[nodiscard]] Made EClip(double groove, double outer, double thickness, double opening);

[[nodiscard]] Made RoundRivet(double diameter, double length, double headDiameter, double height);
[[nodiscard]] Made SunkRivet(double diameter, double length, double headDiameter);
[[nodiscard]] Made BlindRivet(double diameter, double length, double headDiameter, double height, double mandrel);

} // namespace spark3d::generators::parts
