#pragma once

#include "spark3d/rocketry/atmosphere.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::rocketry {

/// Drag coefficients, all for the area `RocketAerodynamics::ReferenceArea`.
struct DragCoefficients {
    double friction = 0.0;
    double pressure = 0.0; ///< Nose, shoulders, fin edges and launch lugs.
    double base = 0.0;     ///< The low pressure behind the tail.

    [[nodiscard]] double Total() const { return friction + pressure + base; }
};

/// How strongly the air turns a tilted rocket back.
struct NormalForce {
    /// Sideways force coefficient per radian of tilt.
    double slope = 0.0;
    /// Center of pressure, from the nose tip.
    double centerOfPressure = 0.0;
};

/// Drag and stability of a rocket, by the Barrowman method with the extensions of OpenRocket.
///
/// The formulas follow OpenRocket 24.12 (GPL-3.0-or-later, https://openrocket.info) and its
/// technical documentation by S. Niskanen. They are meant for slender rockets at small tilt.
/// Above about Mach 0.9 the results are less certain, and body pieces keep the values they have
/// below the speed of sound for the center of pressure.
class RocketAerodynamics {
public:
    /// The design must have no `Problems()`.
    explicit RocketAerodynamics(const RocketDesign& design);

    /// Cross section of the thickest part of the body.
    [[nodiscard]] double ReferenceArea() const { return referenceArea_; }
    [[nodiscard]] double ReferenceDiameter() const { return referenceDiameter_; }

    [[nodiscard]] DragCoefficients Drag(double speed, const Air& air) const;

    /// `tilt` is the angle between the rocket and the airflow, in radians.
    ///
    /// With three or more fins in a set, the force is the same in every direction.
    /// Others count for the wind direction that is worst: a pair in front makes the rocket less
    /// stable, and a pair at the back does nothing. Side boosters count like the same number of
    /// rockets on the axis, without their effect on each other.
    [[nodiscard]] NormalForce Normal(double mach, double tilt = 0.0) const;

    /// The same for each body piece and each set of fins at a small tilt, from the front of the body
    /// on. Fins that point unevenly count with their mean.
    [[nodiscard]] std::vector<NormalForce> NormalParts(double mach) const;

    /// How strongly the air resists turning about a point `around` from the nose tip, in square
    /// meters. A rocket that turns at `rate` (radians per second) in air that passes at `speed`
    /// feels the moment -q * ReferenceArea() * TurnDamping() * rate / speed. Fins that
    /// point unevenly count for the direction in which they do the least.
    [[nodiscard]] double TurnDamping(double mach, double around) const;

private:
    /// The sections of the body
    void AddSections(const RocketDesign& design, int copies, double& start, int kSlices);
    /// A set of fins
    void AddFins(const FinSet& f, int copies, double turn, double position, const RocketDesign& design, int kSlices);

    struct Point {
        double mach;
        double value;
    };
    struct Section {
        int copies = 1; ///< More beside the rocket
        bool isFirst = false; ///< Nothing is in front of it.
        double start = 0.0;
        double length = 0.0;
        double foreRadius = 0.0;
        double aftRadius = 0.0;
        double wetArea = 0.0;
        double planformArea = 0.0;
        double planformCenter = 0.0; ///< From the nose tip.
        double slope = 0.0;          ///< Of the normal force.
        double center = 0.0;         ///< Center of pressure, from the nose tip.
        /// Pressure drag of a widening piece against Mach, for its own front area.
        std::vector<Point> noseDrag;
    };
    struct Fins {
        int count = 0; ///< On one body
        int copies = 1;
        double interference = 1.0;
        double position = 0.0;
        double bodyRadius = 0.0;
        double thickness = 0.0;
        FinCrossSection crossSection = FinCrossSection::Square;
        double span = 0.0;
        double area = 0.0;
        double aspectRatio = 0.0;
        double meanChord = 0.0;
        double meanChordLead = 0.0;
        double cosMiddleSweep = 1.0;
        double cosLeadSweep = 1.0;

        /// The mean of twice the directions of all fins, as a vector. Zero when they point evenly
        /// to all sides, as three or more in a set do, and 1 long when they lie in one plane.
        double alongX = 0.0;
        double alongY = 0.0;

        [[nodiscard]] bool IsEven() const { return std::hypot(alongX, alongY) < 1e-6; }
        /// The part of the fins that stands across the wind when it is the least.
        [[nodiscard]] double LeastShare() const { return std::max(0.0, 0.5 - 0.5 * std::hypot(alongX, alongY)); }
        [[nodiscard]] double Total() const { return static_cast<double>(count) * copies; }
    };
    struct Lug {
        LaunchLug lug;
        int copies = 1;
    };
    struct Button {
        RailButton button;
        int copies = 1;
    };

    /// Adds a rocket, or `copies` equal ones beside it with their nose tip at `position`.
    void AddBody(const RocketDesign& design, double position, int copies, double turn);

    static double Interpolate(const std::vector<Point>& table, double mach);
    static std::vector<Point> NoseDragTable(const BodySection& section);
    /// The table, continued to rest by a power curve
    static std::vector<Point> WithLowSpeeds(std::vector<Point> table, double sine);
    static double FinSlope(const Fins& fins, double mach, double tilt);
    static double FinCenter(const Fins& fins, double mach);

    std::vector<Section> sections_;
    std::vector<Fins> fins_;
    std::vector<Lug> lugs_;
    std::vector<Button> buttons_;
    double referenceArea_ = 0.0;
    double referenceDiameter_ = 0.0;
    double length_ = 0.0;       ///< From the nose tip to the last body piece or fin.
    double bodyLength_ = 0.0; ///< From the nose tip to the last body piece.
    double roughness_ = 0.0;
};

/// Distance from the center of gravity back to the center of pressure, in body diameters.
/// Negative when the rocket is unstable. 1 to 2 is the usual aim.
[[nodiscard]] double StabilityMargin(const RocketAerodynamics& aerodynamics,
                                     double centerOfGravity,
                                     double mach = 0.3);

} // namespace spark3d::rocketry
