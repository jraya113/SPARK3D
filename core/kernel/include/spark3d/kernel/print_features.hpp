#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/plastic_features.hpp"

#include <vector>

// Features for parts that come out of a 3D printer.
namespace spark3d::kernel {

/// The least width that a printer lays down as a wall: two lines of a usual nozzle.
inline constexpr double kLeastPrintedWall = 0.8;

/// Gives holes that lie flat in the printer a roof that prints without supports.
struct TeardropSpec {
    std::vector<int> faces; // Walls of holes. Empty takes every hole that lies flat
    Vec3 up{0.0, 0.0, 1.0}; // Away from the printer's bed
    double smallest = 2.0;  // Diameter of the smallest hole that changes when `faces` is empty
    bool flat = false;      // Ends level with the top of the hole instead of in a point
};
[[nodiscard]] Result<BodyChange> MakeTeardrops(const Shape& body, const TeardropSpec& spec);

enum class WindowShape {
    Square,
    Triangle,
    Hexagon,
};

/// Windows that take weight out of a plate and leave webs between them.
struct LighteningSpec {
    int face = -1; // Flat
    WindowShape shape = WindowShape::Square;
    double cell = 20.0;  // Of a window, from one flat side to the other. Of a triangle, the length of a side
    double web = 3.0;    // Between two windows
    double margin = 4.0; // To the border of the face and to its holes
    double corner = 2.0;
    double depth = 0.0;  // 0 goes through the body
};
inline constexpr int kMostWindows = 2000;
[[nodiscard]] Result<BodyChange> MakeLightening(const Shape& body, const LighteningSpec& spec);

/// A bolt hole over a pocket for its head, which slides in from the side.
struct BoltPocketSpec {
    std::vector<Axis3> axes; // From the face into the body
    Vec3 side{1.0, 0.0, 0.0}; // The way the pocket opens, across the axes
    double bolt = 5.0;       // Diameter
    double head = 8.5;       // Width of the head or nut
    double headHeight = 3.5;
    double depth = 3.0; // From the face to the roof of the pocket
    double open = 15.0; // How far the pocket goes on to the side of the head
    double clearance = 0.25; // On every side
};
[[nodiscard]] Result<BodyChange> MakeBoltPockets(const BoltPocketSpec& spec);

/// Grooves around a shaft or knob that give fingers a grip.
struct KnurlSpec {
    int face = -1; // The outside of a cylinder
    bool diamond = true; // Two sets of grooves that cross. Otherwise they run straight along the axis
    double pitch = 1.5;  // From groove to groove, around the face
    double depth = 0.5;
    double angleDegrees = 30.0; // Of the crossing grooves, to the axis
};
inline constexpr int kMostKnurlTips = 4000;
/// The space that the grooves take away. The highest points of the grip lie 0.01 mm below the old face.
[[nodiscard]] Result<BodyChange> MakeKnurl(const Shape& body, const KnurlSpec& spec);

} // namespace spark3d::kernel
