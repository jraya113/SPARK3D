#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::io {

/// What a geometric tolerance limits, after ISO 1101 and ASME Y14.5.
enum class ToleranceKind { Straightness,
                           Flatness,
                           Roundness,
                           Cylindricity,
                           LineProfile,
                           SurfaceProfile,
                           Angularity,
                           Perpendicularity,
                           Parallelism,
                           Position,
                           Concentricity,
                           Symmetry,
                           Runout,
                           TotalRunout };

/// The letter in a circle after a value or a datum.
enum class MaterialCondition { None,
                               Maximum, // (M)
                               Least }; // (L)

struct StepSize {
    enum class Kind { Distance, // Between `on` and `to`
                      Length,   // Of an edge
                      Diameter,
                      SphereDiameter,
                      Radius,
                      SphereRadius,
                      Angle,   // Between `on` and `to`, in degrees
                      Other }; // Something that SPARK3D has no size for
    Kind kind = Kind::Distance;
    double value = 0.0;
    std::optional<double> upper; // Added to the value. A size has both or neither
    std::optional<double> lower;
    bool asLimits = false; // Written as the largest and the smallest size
    std::string fit;       // Such as "H7"
    bool exact = false;
    bool reference = false;
    int decimals = 2;
    std::vector<std::string> notes; // Such as "4x"
};

/// A sign with a number, such as "(P)" for a zone that stands out of the part.
struct StepSignValue {
    std::string sign;
    double value = 0.0;
};

struct StepDatum {
    std::string letter;
    MaterialCondition condition = MaterialCondition::None;
    std::vector<std::string> signs{}; // Of `DatumSigns`
    std::optional<StepSignValue> measured{};
};

struct StepTolerance {
    ToleranceKind kind = ToleranceKind::Position;
    bool diameter = false; // The zone is round
    double value = 0.0;
    MaterialCondition condition = MaterialCondition::None;
    /// The most important one first. Several datums in one place form a common datum.
    std::vector<std::vector<StepDatum>> datums;
    bool sphere = false;                // The zone is a ball
    std::vector<std::string> signs{};   // Of `ToleranceSigns`
    std::optional<double> projected{};  // How far the zone stands out of the part
    std::optional<double> largest{};    // What the tolerance may grow to with (M) or (L)
    std::optional<double> runoutAngle{}; // In degrees
    bool allAround = false;
    bool allOver = false;
};

/// A place where a fixture touches a datum, such as A1.
struct StepTarget {
    enum class Kind { Point,
                      Line,
                      Rectangle,
                      Circle,
                      Area };
    Kind kind = Kind::Point;
    std::string letter;
    int number = 0;
    double length = 0.0; // The diameter of a circle
    double width = 0.0;
    std::optional<kernel::Vec3> middle{};
};

/// The signs that can follow a tolerance or a datum, such as "(F)" and "CZ", beside (M), (L) and those
/// with a number, which are only read.
[[nodiscard]] std::vector<std::string> ToleranceSigns();
[[nodiscard]] std::vector<std::string> DatumSigns();

/// How the text of a note starts, to tell its words from the name of a picture.
inline constexpr std::string_view kNoteText = "Note: ";

/// Something that is written on the model, as a STEP file of AP242 holds it. Programs can work with a
/// size, tolerance or datum. Of a text they only show the lines.
struct StepAnnotation {
    enum class Kind { Size,
                      Tolerance,
                      Datum,
                      Target,   // Only for reading
                      Text };
    Kind kind = Kind::Text;
    std::string text;               // What it says, on one line. The letter of a datum
    std::vector<kernel::Shape> on;  // Faces or edges of the parts, such as both halves of a hole
    std::vector<kernel::Shape> to;  // The other end of a distance or an angle
    StepSize size;
    StepTolerance tolerance;
    StepTarget target;

    // How it looks. A file from another program may leave out the plane.
    bool hasPlane = false;
    kernel::Vec3 at{};                             // Of the text
    kernel::Vec3 right{1.0, 0.0, 0.0};             // The way that the text reads
    kernel::Vec3 up{0.0, 0.0, 1.0};
    std::vector<std::vector<kernel::Vec3>> lines;  // Only for writing
};

} // namespace spark3d::io
