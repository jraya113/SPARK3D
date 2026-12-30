#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

// Bodies that help with 3D printing: a hinge that prints in one go, pieces that fit the printer, and a
// plate that shows which fit a printer makes.
namespace spark3d::kernel {

/// Two leaves around a pin. They lie on the plane z = 0, with the pin along X.
struct PrintHingeSpec {
    double length = 40.0;
    int knuckles = 5;      // An odd number from 3 on
    double diameter = 8.0; // Of the knuckles
    double pin = 3.5;
    double leaf = 15.0;    // Width of a leaf
    double thickness = 2.4; // Of a leaf
    double clearance = 0.4;
};
struct HingeHalves {
    Shape withPin;
    Shape other;
};
[[nodiscard]] Result<HingeHalves> MakePrintHinge(const PrintHingeSpec& spec);

/// The room of a 3D printer, and the pins that line up the pieces.
struct BedSplitSpec {
    double bedX = 220.0;
    double bedY = 220.0;
    double height = 250.0;
    int up = 2; // The axis of the model that stands upright in the printer: 0 for X, 1 for Y, 2 for Z
    double pin = 4.0; // Diameter. 0 leaves the pins out
    double pinDepth = 6.0; // Of the hole in each piece
    double clearance = 0.15;
};
inline constexpr int kMostBedPieces = 200;
struct BedPieces {
    std::vector<Shape> pieces;
    std::vector<Shape> pins; // At their places in the pieces
    int cutsWithoutPins = 0; // Where the body is too thin for them
    /// From the body to the first piece. Empty when that is not known.
    std::optional<TopologyHistory> history{};
};
/// Fails when the body fits as it is.
[[nodiscard]] Result<BedPieces> SplitForBed(const Shape& body, const BedSplitSpec& spec);

/// A plate with holes or pegs in even steps around a size, each with its difference next to it.
struct FitCouponSpec {
    bool pegs = false;
    double diameter = 5.0;
    double first = -0.2; // Difference of the smallest one
    double step = 0.1;
    int count = 7;
    double thickness = 3.0;
};
/// It lies on the plane z = 0, with one corner at the origin.
[[nodiscard]] Result<Shape> MakeFitCoupon(const FitCouponSpec& spec);

} // namespace spark3d::kernel
