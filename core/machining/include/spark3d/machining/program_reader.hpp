#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/machining/machine.hpp"

#include <string>
#include <string_view>
#include <vector>

// Reads G-code the way a machine does. Nothing here is shared with what writes the programs, so that
// a mistake there is seen.
namespace spark3d::machining {

enum class IssueKind {
    Unreadable,     // A line that is not G-code
    UnknownCommand, // The machine does not know it, or this reader cannot follow it
    NoFeed,
    TooFast,
    SpindleOff,
    SpindleSpeed,
    BadArc,
    Travel,
    UnknownTool,
    FastThroughMaterial,
    CutsPart,
    CutsTable,
    ShankTouches,
    HolderTouches,
    LeftRunning, // The spindle or the beam is still on at the end
    NoEnd,
    NotCutOut,   // A flat part still hangs on the sheet
    CutTooEarly, // The outline comes before a hole of the same part
    OffSheet,
};

struct Issue {
    IssueKind kind = IssueKind::Unreadable;
    int line = 0;        // Of the program, from 1. 0 for the whole program
    std::string message; // A sentence
    bool blocks = true;  // The program must not be used
    kernel::Vec3 at{};   // Where, in the coordinates of the program
    bool hasPlace = false;
};

/// One straight or round move
struct Motion {
    int line = 0;
    bool rapid = false;
    kernel::Vec3 from{};
    kernel::Vec3 to{};
    kernel::Vec2 center{}; // Of an arc
    double turn = 0.0;     // Of an arc, in radians, counter-clockwise seen from above. 0 is straight
    double feed = 0.0;     // In mm/min
    double speed = 0.0;    // The number after S
    bool on = false;       // The spindle, the beam or the torch
    int tool = 0;          // 0 before the first tool was called

    [[nodiscard]] double Length() const noexcept;
    /// The place after this part of the way, from 0 to 1
    [[nodiscard]] kernel::Vec3 At(double part) const noexcept;
};

struct Program {
    std::vector<Motion> motions;
    std::vector<Issue> issues; // At most a hundred
    double pauses = 0.0;       // In seconds
    double seconds = 0.0;      // About how long it runs, without starting and stopping
    int starts = 0;            // How often the spindle, the beam or the torch goes on
    kernel::BoundingBox reach{}; // Of all places that the tool goes to
    int lines = 0;

    [[nodiscard]] bool IsBlocked() const noexcept;
};

/// Follows the program from its first line. All lengths come out in mm, from the zero point of the program.
/// A laser stays at the same height, also when the program never names it.
[[nodiscard]] Program Read(std::string_view text, const Machine& machine);

} // namespace spark3d::machining
