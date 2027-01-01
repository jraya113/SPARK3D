#pragma once

#include "spark3d/assembly/clearance.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/generators/library.hpp"

#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace spark3d::document {

/// What is wrong with a screw and the parts that it holds.
struct StackNote {
    enum class Kind {
        TooShortForNut,  // Ends before the nut does. `value`: how much is missing, in mm
        BarelyThroughNut, // Less than one thread comes out of the nut. `value`: what comes out
        ShortThread,     // Holds in less than one diameter of thread. `value`: the thread that holds
        HitsBottom,      // Longer than its hole. `value`: how much too long
        NoHole,          // `part` has no hole for the screw
        NothingHolds,    // Neither a nut nor a threaded hole
        Gap,             // `value`: how far apart the parts are in front of `part`
        OtherNut,        // The thread of the nut `part` is not that of the screw
        OtherWasher,     // The washer `part` is for another size
    };
    Kind kind{};
    double value = 0.0;
    std::string part{}; // The ID of a body
};

/// A placed screw or bolt of the library, with what it holds. All sizes are in mm, and all parts are
/// IDs of bodies.
struct FastenerStack {
    std::string bodyId;
    std::string featureId; // Of the placed part. Copies by a pattern have the same one
    double diameter = 0.0;
    double pitch = 0.0;
    double length = 0.0;
    std::vector<std::string> held;    // Between the head and what holds the thread, in order
    std::vector<std::string> washers; // In order
    std::vector<std::string> nuts;    // In order. Empty for a screw in a threaded hole
    std::string threadedPart;         // Has the threaded hole. Empty with a nut
    double grip = 0.0;       // From under the head to the nut or the threaded hole
    double engagement = 0.0; // Of the thread, in the nut or the hole
    std::optional<double> protrusion; // Out of the last nut. Negative when the screw ends inside
    /// The shortest usual length that fits, when it is not the one that the screw has.
    std::optional<double> betterLength;
    std::string betterKey; // The library key with that length
    std::vector<StackNote> notes;
};

/// Checks each screw and bolt that was placed from the library. Screws in the files of
/// sub-assemblies and those of Bolted Joint features are not among them, and eye bolts, shoulder
/// screws and lag screws neither.
[[nodiscard]] std::vector<FastenerStack> AnalyzeFasteners(const ICommandSession& session);

/// Which bodies are screws, nuts and washers from the library, with the direction in which a screw comes out.
struct Fastener {
    generators::LibraryGroup group{};
    kernel::Vec3 out{};
};
[[nodiscard]] std::map<std::string, Fastener> FastenersOf(const ICommandSession& session);

/// The shortest usual length for a screw with its head at `place`, in the unit of its family: into the threaded hole
/// that is there, or through the parts and a nut. Nothing when there are no parts, or for a part without a length.
[[nodiscard]] std::optional<double> LengthForParts(const ICommandSession& session, const generators::LibraryItem& item,
                                                   const kernel::Plane3& place);
/// The same for several screws of one kind, each with its head at one of `places`.
[[nodiscard]] std::vector<std::optional<double>> LengthsForParts(const ICommandSession& session, const generators::LibraryItem& item,
                                                                 std::span<const kernel::Plane3> places);

/// Takes out the overlaps of a screw with its nut or tapped hole that are only the thread. Returns how many.
int LeaveOutThreads(assembly::ClearanceReport& report, const ICommandSession& session);

} // namespace spark3d::document
