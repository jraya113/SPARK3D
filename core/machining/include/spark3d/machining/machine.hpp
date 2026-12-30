#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>

namespace spark3d::machining {

enum class ToolShape {
    Flat,
    Ball,
    Bull, // Flat, with a round corner
};

/// An end mill. All sizes are in mm.
struct Tool {
    int number = 1; // In the tool changer, and in the program
    std::string name;
    ToolShape shape = ToolShape::Flat;
    double diameter = 6.0;
    double corner = 0.0;     // Radius of the corner. Bull only
    double cutLength = 20.0; // Of the edges that cut, from the tip
    double reach = 30.0;     // From the tip to the holder
    double holder = 40.0;    // Diameter of the holder
    int edges = 2;

    [[nodiscard]] double Radius() const noexcept { return diameter / 2.0; }
    /// The radius where the end of the tool turns up: 0 for a flat one, the whole radius for a ball.
    [[nodiscard]] double CornerRadius() const noexcept;
    /// How far the tool is above its tip, this far from its axis. Only within its radius.
    [[nodiscard]] double Lift(double fromAxis) const noexcept;
};

/// Why such a tool cannot exist, or nothing.
[[nodiscard]] std::string ProblemOf(const Tool& tool);

enum class MachineKind {
    Mill, // Also a router
    Laser,
    Plasma,
};

/// The program in the machine that reads the G-code
enum class Controller {
    Grbl, // Version 1.1
    LinuxCnc,
    Mach3,
    Other,
};

struct Machine {
    std::string name;
    MachineKind kind = MachineKind::Mill;
    Controller controller = Controller::Grbl;
    kernel::Vec3 travel{};         // How far each axis can go, in mm. 0 is not known
    double fastest = 0.0;          // The highest feed, in mm/min. 0 is not known
    double rapid = 3000.0;         // Of moves without cutting, in mm/min. Only for the time that a program takes
    double slowestSpindle = 0.0;   // In turns per minute
    double fastestSpindle = 0.0;   // 0 is not known
    double fullPower = 1000.0;     // The number after S that gives a laser its full power
    bool changesTools = false;     // Knows M6
    bool pauseInMilliseconds = false; // What the number of G4 P counts
};

/// A machine with what is usual for the controller. Its travel is not known.
[[nodiscard]] Machine UsualMachine(MachineKind kind, Controller controller);

} // namespace spark3d::machining
