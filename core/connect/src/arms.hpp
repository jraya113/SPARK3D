#pragma once

#include "course.hpp"
#include "terminals.hpp"

#include <TopoDS_Shape.hxx>

#include <optional>
#include <vector>

namespace spark3d::connect {

/// A right-angled frame that moves along a course and turns no more than it has to.
struct Frame {
    Vec3 at{};
    Vec3 along{};
    Vec3 x{};
    Vec3 y{};
};

struct Arm {
    Course course;
    const Terminal* start = nullptr; // Null where it comes out of a hub
    const Terminal* end = nullptr;   // Null where it ends in a hub
    double startRadius = 1.0;
    double endRadius = 1.0;
    double startLift = 1.0; // How far it runs straight at the start and at the end
    double endLift = 1.0;
    double startStraight = 1.0; // Of that, how far before its first bend, and the radius of this bend
    double endStraight = 1.0;
    double startBend = 1.0e100;
    double endBend = 1.0e100;
    double startSink = 0.0; // How deep it starts within a body that is cut away afterwards
    double endSink = 0.0;
    std::optional<Vec3> flat{}; // The thin side of a flat arm, where all of it can keep this direction
};

enum class Section { Round, Flat, Square };

/// How many points the outline of a round arm has.
inline constexpr int kRingPoints = 36;

/// The outlines of an arm at some places along its course.
struct Stations {
    std::vector<Frame> frames;
    std::vector<std::vector<Vec3>> rings;
    bool fits = true; // False when a foot is too wide for the bend that follows it
};
/// `inset` moves the corners of a foot with flat sides towards its middle.
[[nodiscard]] Stations StationsOf(const Arm& arm, Section section, const std::vector<double>& places, double inset = 0.0);

/// How far an arm keeps the outline of its foot.
[[nodiscard]] double HeldLength(const Terminal& t, double lift);

/// Null when the arm cannot be made.
[[nodiscard]] TopoDS_Shape SolidArm(const Arm& arm, Section section);

} // namespace spark3d::connect
