#pragma once

#include "spark3d/generators/gears.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

// Belts and chains with the two wheels that they run on. Sizes are in mm.
namespace spark3d::generators {

/// The numbers are stored in saved documents, so append and never reorder.
enum class DriveKind { VBelt,
                       TimingBelt,
                       Chain };

/// The names of the sizes, such as "SPA" or "08B". A saved document holds a place in this list, so append.
[[nodiscard]] const std::vector<std::string>& DriveSizes(DriveKind kind);

struct DriveSpec {
    DriveKind kind = DriveKind::VBelt;
    int size = 0;                 // In DriveSizes
    double diameter = 100.0;      // Of V-belt pulleys, where the belt runs (datum diameter)
    double matingDiameter = 200.0;
    int teeth = 20;               // Of toothed pulleys and sprockets
    int matingTeeth = 40;
    double centerDistance = 300.0;
    bool standardLength = true;   // Changes the distance a little, so that a standard belt or an even chain fits
    int strands = 1;              // Belts side by side, or the strands of a chain
    double width = 15.0;          // Of a toothed belt
    bool flanges = true;          // Beside a toothed belt, on the first wheel
    bool simple = false;          // A smooth band in place of the links or teeth of the belt
};

struct DriveFacts {
    double diameter = 0.0; // On the pitch or datum circle
    double matingDiameter = 0.0;
    double outerDiameter = 0.0;
    double matingOuterDiameter = 0.0;
    double centerDistance = 0.0; // The one that is used
    double length = 0.0;         // Of the belt or chain
    int pitches = 0;             // Teeth of the belt or links of the chain. 0 for a V-belt
    double ratio = 0.0;
    double wrap = 0.0;           // Degrees that the belt touches the smaller wheel
    double wheelWidth = 0.0;
    double breakingLoad = 0.0;   // N, of the whole chain. 0 for belts
    std::string note;            // What a designer should know, in English
};
[[nodiscard]] kernel::Result<DriveFacts> DescribeDrive(const DriveSpec& spec);

/// The first wheel turns around the Z axis and the second one lies on the +X side. The middle of all of
/// them is at Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeDriveWheel(const DriveSpec& spec, bool second, const GearBody& body = {});
[[nodiscard]] kernel::Result<kernel::Shape> MakeBeltOrChain(const DriveSpec& spec);

} // namespace spark3d::generators
