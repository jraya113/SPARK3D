#pragma once

#include "spark3d/assembly/constraint_types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Parts that move under forces, without a document. In mm, kg, seconds, N, N·m and degrees.

namespace spark3d::motion {

using kernel::Plane3;
using kernel::Vec3;

struct Body {
    Plane3 place{};
    bool fixed = false;
    double massKg = 1.0;
    Vec3 center{};                    // The middle of the mass, in the coordinates of the part
    std::array<double, 6> inertia{1.0, 1.0, 1.0, 0.0, 0.0, 0.0}; // xx, yy, zz, xy, xz, yz around it, in kg·mm²
    std::vector<std::vector<Vec3>> pieces; // Corners of convex pieces, for collisions. In the coordinates of the part
    double size = 100.0;              // The largest side, in mm
};

/// What a constraint does to the motion between two bodies: which of the six ways it takes away. `master` has
/// the axes, and a point of `slave` is held in them.
struct Hold {
    enum class Way {
        Axes,       // Takes away the ways of `held`
        Distance,   // Two points keep their distance
        AroundAxis, // `slavePoint` keeps its distance from the axis Z, and its height along it
    };
    std::size_t source = 0; // Number of the constraint
    Way way = Way::Axes;
    std::size_t master = 0;
    std::size_t slave = 0;
    Vec3 point{}; // In the model, as the bodies are at the beginning
    Vec3 slavePoint{};
    Vec3 x{1.0, 0.0, 0.0};
    Vec3 z{0.0, 0.0, 1.0};
    std::array<bool, 6> held{}; // Slides along X, Y, Z, turns around X, Y, Z
    // How far it can go from where it is at the beginning, in mm and degrees
    std::optional<assembly::Range> slide{};
    std::optional<assembly::Range> turn{};
};

/// Two joints that move together. See assembly::Coupling. Here the joints are numbers of holds.
struct Coupled {
    std::size_t source = 0;
    std::size_t first = 0;
    std::size_t second = 0;
    bool secondSlides = false;
    double firstFactor = 1.0;
    double secondFactor = 1.0;
};

/// Turns or slides a joint.
struct Motor {
    enum class Drive {
        Speed,    // rpm or mm/s
        Effort,   // N·m or N
        Position, // Degrees or mm from where it is at the beginning, reached gently at `until`
    };
    std::size_t hold = 0;
    bool slides = false;
    Drive drive = Drive::Speed;
    double value = 0.0;
    double most = 0.0; // N·m or N that a motor with a speed can give. 0 is as much as it takes
    double from = 0.0; // Seconds. Before that it does nothing
    double until = 0.0; // 0 is for good
};

/// A spring with a damper between two points. A fixed body stands for a place in the model.
struct Spring {
    std::size_t bodyA = 0;
    std::size_t bodyB = 0;
    Vec3 pointA{}; // In the model at the beginning
    Vec3 pointB{};
    double newtonPerMm = 1.0;
    double newtonSecondPerMm = 0.0;
    std::optional<double> restLength; // Without it, the length at the beginning
};

struct Push {
    std::size_t body = 0;
    Vec3 point{}; // In the model at the beginning
    Vec3 newton{};
    bool turnsWithBody = false;
    double from = 0.0;
    double until = 0.0; // 0 is for good
};

struct Floor {
    Vec3 point{};
    Vec3 up{0.0, 0.0, 1.0};
};

struct Scene {
    std::vector<Body> bodies;
    std::vector<Hold> holds;
    std::vector<Coupled> coupled;
    std::vector<Motor> motors;
    std::vector<Spring> springs;
    std::vector<Push> pushes;
    Vec3 gravity{0.0, 0.0, -9810.0}; // mm/s²
    bool collides = false;
    /// Pairs that stop each other also without `collides`
    std::vector<std::pair<std::size_t, std::size_t>> contacts;
    std::optional<Floor> floor;
    double friction = 0.3;
    double bounce = 0.0; // From 0 to 1
};

struct BodyState {
    Plane3 place{};
    Vec3 center{};       // The middle of the mass, in the model
    Vec3 velocity{};     // Of the middle, mm/s
    Vec3 acceleration{}; // mm/s²
    Vec3 spin{};         // Degrees per second, around the axes of the model
};

/// What a joint carries and where it is.
struct HoldState {
    double newton = 0.0;
    double newtonMeter = 0.0;
    double turn = 0.0;  // Degrees from the beginning, also beyond a full turn
    double slide = 0.0; // mm from the beginning
};

struct MotorState {
    double effort = 0.0; // N·m or N
    double watt = 0.0;
};

struct Moment {
    double seconds = 0.0;
    std::vector<BodyState> bodies;
    std::vector<HoldState> holds;
    std::vector<MotorState> motors;
    std::vector<double> springs; // N, positive when it pulls
};

} // namespace spark3d::motion
