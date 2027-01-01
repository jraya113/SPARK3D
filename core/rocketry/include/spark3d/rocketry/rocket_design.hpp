#pragma once

#include <string>
#include <variant>
#include <vector>

namespace spark3d::rocketry {

// All values are in SI units: meters, kilograms, seconds, newtons and radians.
// Positions run from the tip of the nose towards the tail.

enum class NoseShape { Conical, Ogive, Ellipsoid, PowerSeries, ParabolicSeries, HaackSeries };

/// One piece of the outer body: a nose cone, a straight tube, a shoulder or a boattail.
/// The pieces follow each other without gaps, from the nose to the tail.
struct BodySection {
    std::string name;
    double length = 0.0;
    double foreRadius = 0.0;
    double aftRadius = 0.0;
    /// Wall thickness. A value of the radius or more makes a solid piece.
    double wallThickness = 0.0;
    double density = 0.0;
    /// Used where the two radii differ.
    NoseShape shape = NoseShape::Conical;
    /// Ogive: 0 cone to 1 tangent ogive. Power series: the exponent, 0 to 1. Parabolic series:
    /// 0 to 1. Haack series: 0 (von Karman) to 1/3 (least volume drag). Unused by the others.
    double shapeParameter = 1.0;
    /// Stages count from the nose. Stage 0 flies to the top, and the last one drops off first.
    int stage = 0;
    double youngsModulus = 0.0; ///< Of the material along the axis, in pascal. 0 when it is not known.
    double crushStrength = 0.0; ///< The pressure that crushes the material, in pascal. 0 when it is not known.

    /// Outer radius at a distance from the front of the piece.
    [[nodiscard]] double RadiusAt(double x) const;
};

enum class FinCrossSection { Square, Rounded, Airfoil };

/// A corner of a fin: `x` from the front of the root chord to the tail, `y` out from the body.
struct FinPoint {
    double x = 0.0;
    double y = 0.0;
};

inline constexpr std::size_t kMostFinCorners = 200;

/// Equal flat fins spaced evenly around the body.
struct FinSet {
    std::string name;
    int count = 3;
    /// Distance from the nose tip to the front of the root chord.
    double position = 0.0;
    double thickness = 0.0;
    double density = 0.0;
    FinCrossSection crossSection = FinCrossSection::Square;
    /// The outline from the front of the root to its back. Both ends have y = 0.
    std::vector<FinPoint> outline;
    int stage = 0;
    bool isSmooth = false; ///< The points lie on a curve. Otherwise they are corners with straight edges.
    double turn = 0.0; ///< Of the first fin around the body. On a side booster it counts from outward.
    double shearModulus = 0.0; ///< Of the material, in pascal. 0 when it is not known.

    [[nodiscard]] double RootChord() const;
    [[nodiscard]] double Span() const;
};

[[nodiscard]] std::vector<FinPoint> TrapezoidalFin(double rootChord,
                                                   double tipChord,
                                                   double sweepLength,
                                                   double span);
[[nodiscard]] std::vector<FinPoint> EllipticalFin(double rootChord, double span);
/// What keeps these corners from being the outline of a fin, or nothing. The outline starts and
/// ends on the body and is above it everywhere else.
[[nodiscard]] std::string OutlineProblem(const std::vector<FinPoint>& outline);

/// A tube on the outside that guides the rocket along a launch rod.
struct LaunchLug {
    double position = 0.0;
    double length = 0.0;
    double outerRadius = 0.0;
    double innerRadius = 0.0;
    double density = 0.0;
    int stage = 0;
};

/// A round button on the outside that slides in the slot of a launch rail. It has a wide base, a narrow
/// middle and a wide rim.
struct RailButton {
    double position = 0.0; ///< Of its middle.
    double outerRadius = 0.0;
    double innerRadius = 0.0;
    double height = 0.0; ///< From the body to the outside of the rim.
    double baseThickness = 0.0;
    double rimThickness = 0.0;
    double density = 0.0;
    int stage = 0;

    [[nodiscard]] double Volume() const;
    /// How much of the air it meets, seen from the front.
    [[nodiscard]] double FrontArea() const;
};

/// Anything inside with a known mass: electronics, a parachute, a ring, a ballast weight.
struct MassItem {
    std::string name;
    double mass = 0.0;
    double position = 0.0; ///< Front end.
    double length = 0.0;
    double radius = 0.0;
    double innerRadius = 0.0; ///< Of a ring or a tube.
    int stage = 0;
};

/// Where the motors of a stage sit. Several equal motors side by side burn together.
struct MotorMount {
    double aftPosition = 0.0; ///< Of the back end of the motors, from the nose tip.
    double diameter = 0.0;    ///< Room inside each tube.
    int count = 1;
    int stage = 0;
};

struct SideGroup;

struct RocketDesign {
    std::string name;
    std::vector<BodySection> body;
    std::vector<FinSet> fins;
    std::vector<LaunchLug> lugs;
    std::vector<MassItem> masses;
    /// Height of the bumps in the surface. 60 micrometers is regular paint.
    double surfaceRoughness = 60e-6;
    /// At most one for each stage.
    std::vector<MotorMount> mounts;
    /// Smaller rockets beside this one: boosters that drop off, or pods that stay.
    std::vector<SideGroup> sides;
    std::vector<RailButton> buttons;

    [[nodiscard]] int StageCount() const;
    /// The mount of a stage, or one without room when it has none.
    [[nodiscard]] MotorMount MountOf(int stage) const;
    /// The rocket after everything behind this stage has dropped off.
    [[nodiscard]] RocketDesign UpTo(int stage) const;

    /// The rocket itself, without those beside it.
    [[nodiscard]] double BodyLength() const;
    /// Where the last body ends, also of those beside the rocket. It stands on this end.
    [[nodiscard]] double Tail() const;
    /// Of the thickest body, also of those beside the rocket.
    [[nodiscard]] double MaxRadius() const;
    /// Where a body piece starts, from the nose tip.
    [[nodiscard]] double SectionStart(std::size_t index) const;
    /// Outer body radius at a distance from the nose tip, 0 outside the body.
    [[nodiscard]] double RadiusAt(double position) const;
    /// What is wrong with the design, in plain words. Empty when it can be calculated.
    /// The calculations below expect a design without problems.
    [[nodiscard]] std::vector<std::string> Problems() const;
};

/// Equal small rockets, spaced evenly around the body.
struct SideGroup {
    std::string name;
    int count = 2;
    double position = 0.0; ///< From the nose tip of the rocket to their own.
    double distance = 0.0; ///< Between their axis and that of the rocket.
    double turn = 0.0;     ///< Of the first one around the rocket.
    int stage = 0;         ///< The stage of the rocket that carries them.
    bool dropsOff = true;  ///< On their own, after their motors have burnt out.
    /// One of them. Positions count from its own nose tip. It has one stage and nothing beside it.
    RocketDesign design;
};

} // namespace spark3d::rocketry
