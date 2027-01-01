#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::generators {

// The library of standard parts. Nothing is stored as a model: each part is built from a few numbers
// when it is needed. Dimensions were entered as plain numbers from the standards named with each
// family and compared with tables that makers and distributors publish.

enum class LibraryGroup {
    Bolts,
    SetScrews, // With studs and threaded rods
    Nuts,
    Washers,
    Pins,
    Rivets,
    Rings,
    Steel,
    Bearings,
    Extrusions,
    ExtrusionHardware,
    Keys,
    Seals,
    LinearMotion,
    Lumber,
    HobbyMotors,
    HobbyServos,
    HobbyPower, // Speed controllers, batteries, and their plugs
    HobbyElectronics,
    HobbyAirframe, // Propellers and tubes
};
inline constexpr int kLibraryGroups = 20;
[[nodiscard]] std::string LibraryGroupName(LibraryGroup group);

/// What the maker says about a part that is bought ready to use, such as a servo.
struct BoughtPart {
    std::string maker;
    std::string number; // To order it. The name of the model when the maker has no number
    std::string about;  // "Brushless motor, 1855 Kv, 6S, up to 35 A"
    std::string link;   // The page that the values come from
    double weightKg = 0.0; // 0 when it is not published. Otherwise the part weighs this, whatever its material
    std::string drawnAsUsual{}; // What is not published and drawn in the usual way: "the length of the shaft"
    double weightPerMeterKg = 0.0; // For what is cut to a length, in place of `weightKg`
};

struct LibrarySize {
    std::string name; // "M8" or "1/4-20 UNC". Saved documents hold it, so never change one.
    std::vector<double> values; // In mm, in the order that the family wants
    std::vector<double> lengths; // The usual ones, in mm or inches as the family is. Empty without a length
    std::string note{}; // Shown with the name where that says too little, such as "20 x 47 x 14 mm". Not saved
    std::shared_ptr<const BoughtPart> bought{}; // Null for parts that follow a standard
};

struct LibraryFamily {
    std::string id; // Saved documents hold it, so never change one.
    std::string name; // "Hex head screw"
    std::string standard; // "ISO 4017"
    LibraryGroup group = LibraryGroup::Bolts;
    bool inch = false;
    bool anyLength = false; // Cut to length, so any length is fine
    std::vector<LibrarySize> sizes;
    /// The length is in mm.
    std::function<kernel::Result<kernel::Shape>(const std::vector<double>& values, double length)> make;
    /// What it is sold in, as IDs of the materials library. The usual one comes first.
    std::vector<std::string> materials{};
};
[[nodiscard]] const std::vector<LibraryFamily>& LibraryFamilies();
[[nodiscard]] const LibraryFamily* FindLibraryFamily(std::string_view id);

/// One part of the library.
struct LibraryItem {
    std::string family;
    std::string size;
    double length = 0.0; // In the unit of the family. 0 without a length
    bool modeledThread = false; // Cut into the solid. Otherwise the thread is only shown
    std::string material{}; // An ID of the materials library. Empty for the usual one of the family
};

/// Null for a family or a size that is not known.
[[nodiscard]] const LibrarySize* FindLibrarySize(const LibraryItem& item);
/// What the maker says that it weighs, in kg. 0 when that is not published or the part follows a standard.
[[nodiscard]] double WeightFromMaker(const LibraryItem& item);

/// How an assembly names a part of the library where it would name a file otherwise, such as
/// "library:iso-4017?size=M8&length=30". "&material=" follows for another material than the usual one, and
/// "&thread=modeled" when the thread is cut.
[[nodiscard]] std::string LibraryKey(const LibraryItem& item);
[[nodiscard]] bool IsLibraryKey(std::string_view text);
/// Empty when the text is not a key. The family and the size may still be unknown.
[[nodiscard]] std::optional<LibraryItem> ReadLibraryKey(std::string_view key);

/// "30 mm", or "1-1/4 in" for a family in inches.
[[nodiscard]] std::string LibraryLengthText(const LibraryFamily& family, double length);

/// "Hex head screw ISO 4017 M8 x 30". Falls back to the ID for a family that is not known.
[[nodiscard]] std::string LibraryPartName(const LibraryItem& item);

/// The ID of what the part is made of. Empty for a family that is not known.
[[nodiscard]] std::string MaterialOfPart(const LibraryItem& item);

/// The key of the same part to order: how its thread is made in the model does not matter there.
[[nodiscard]] std::string OrderKey(std::string_view key);

/// The thread on the shank of a screw or a rod, from its lower end, or in a nut. All sizes are in mm.
struct PartThread {
    double diameter = 0.0; // The outside of the thread
    double pitch = 0.0;
    double length = 0.0; // Without the chamfer at the end. 0 when it covers the whole shank
    bool inch = false;
    bool forWood = false; // The thread of a lag screw, only good enough to look at
};
/// Empty for a part without a thread, and for nuts.
[[nodiscard]] std::optional<PartThread> ThreadOfPart(const LibraryItem& item);
/// The one in a nut, over the whole of its hole. Empty for everything else.
[[nodiscard]] std::optional<PartThread> ThreadOfNut(const LibraryItem& item);

/// Whether `modeledThread` makes a difference.
[[nodiscard]] bool CanCutThread(const LibraryItem& item);

/// The narrow hole of a nut before its thread is cut. Without a cut thread, the hole is as wide as the screw.
[[nodiscard]] double CoreOfNut(double diameter, double pitch);

/// Heads, washers, nuts and rings stand on Z = 0, and shanks and pins go down from there. Steel
/// starts at Z = 0 and goes up. With a modeled thread, `cut` gets what became of the faces and edges
/// of the part without it.
[[nodiscard]] kernel::Result<kernel::Shape> MakeLibraryPart(const LibraryItem& item, kernel::TopologyHistory* cut = nullptr);

} // namespace spark3d::generators
