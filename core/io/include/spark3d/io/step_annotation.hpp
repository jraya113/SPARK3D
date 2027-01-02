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
                      Angle,   // Between `on` and `to`, or of a cone without `to`, in degrees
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

/// The part of a face that a tolerance is for, such as each 25 x 25 mm of it.
struct StepUnitArea {
    double length = 0.0; // Or the diameter of a circle
    double width = 0.0;  // 0 for a length alone
    bool circle = false;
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
    std::optional<StepUnitArea> each{};
    std::optional<double> outside{}; // Of the zone of a profile: how much of it is outside of the material
    bool allAround = false;
    bool allOver = false;
    bool hasOwnSign = false;           // Of a lower row: it stands for itself and does not refine the one above
    std::vector<StepTolerance> more{}; // The lower rows of the frame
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
    kernel::Vec3 away{0.0, 0.0, 1.0}; // From the part, square to its face. Only for writing
};

/// The signs that can follow a tolerance or a datum, such as "(F)" and "CZ", beside (M), (L) and those
/// with a number, which are only read.
[[nodiscard]] std::vector<std::string> ToleranceSigns();
[[nodiscard]] std::vector<std::string> DatumSigns();

/// How the text of a note starts, to tell its words from the name of a picture.
inline constexpr std::string_view kNoteText = "Note: ";

/// Each part of an assembly can have a datum A. In the list of a file, the letters of the others have this and a number behind
/// them, such as "A~2". The file itself has the letters alone.
inline constexpr char kLetterNumber = '~';

/// Something that is written on the model, as a STEP file of AP242 holds it. Programs can work with a
/// size, tolerance or datum. Of a text they only show the lines.
struct StepAnnotation {
    enum class Kind { Size,
                      Tolerance,
                      Datum,
                      Target,
                      Text };
    Kind kind = Kind::Text;
    enum class Topic { Note,
                       Texture, // Of a surface
                       Weld };
    Topic topic = Topic::Note; // Of a text. Only for writing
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
    std::size_t filled = 0;                        // How many of the last lines are outlines to fill, such as letters
    int number = 0;                                // Of a tolerance, or the one of its picture after reading
    std::vector<std::string> words{};              // The lines of a text, as data on its face. Only for writing
};

/// A view of the model with some of its annotations.
struct StepView {
    std::string name;
    kernel::Vec3 eye{};
    kernel::Vec3 target{};
    kernel::Vec3 up{0.0, 0.0, 1.0};
    double height = 100.0;                // What is seen at the target, in mm
    bool perspective = false;
    std::vector<std::size_t> annotations; // Their places in the list of the file
    struct Cut {
        kernel::Vec3 at{};
        kernel::Vec3 away{}; // Toward what is cut off
    };
    std::optional<Cut> cut{};
};

/// What a document says about itself.
struct StepProduct {
    std::string number;
    std::string revision;
    std::string description;
};

} // namespace spark3d::io
