#pragma once

#include "spark3d/aircraft/airplane_flight.hpp"
#include "spark3d/aircraft/fuselage.hpp"
#include "spark3d/aircraft/mass_items.hpp"
#include "spark3d/aircraft/multirotor_flight.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::aircraft {

/// Turns a part around X, then Y, then Z, and moves it afterwards.
struct PartPlace {
    kernel::Vec3 turnDeg{};
    kernel::Vec3 moveMm{};
};

[[nodiscard]] kernel::Result<kernel::Shape> PlacePart(const kernel::Shape& part, const PartPlace& place);

struct DesignPart {
    std::string name;
    std::filesystem::path file; // STEP
    std::vector<PartPlace> places;
};

struct AirplaneDesign {
    AirplaneShape shape;
    std::vector<std::string> wingNames;    // As many as there are wings
    std::vector<FuselageSection> fuselage; // Only for the picture. May be empty
    double cruiseMs = 12.0;
    /// `air` is empty. AnalyzeAirplane fills it for `centerOfGravity`.
    Airplane airplane;
};

/// An aircraft to start from, with its data for a flight. Either a drone or an airplane.
struct ReadyDesign {
    std::string id;   // The name of its folder. Empty when it comes from a document
    std::string data; // The text of design.json, which a document can keep
    std::string name;
    std::string summary;
    std::string notes;

    /// What the license asks to show together with the design.
    std::string author;
    std::string license;     // As an SPDX name
    std::string licenseLink; // Empty when `licenseFile` holds the text
    std::filesystem::path licenseFile;
    std::string source;  // Where the design comes from. Empty for SPARK3D's own
    std::string changes; // What SPARK3D changed in it

    std::vector<DesignPart> parts; // Empty when the shape is made from the numbers
    /// Of the parts' own axes, which point forward and up when the aircraft hovers or flies level.
    kernel::Vec3 forward{1.0, 0.0, 0.0};
    kernel::Vec3 up{0.0, 0.0, 1.0};
    std::vector<MassItem> masses; // In the axes of the parts, or of the wings for an airplane

    std::optional<Multirotor> multirotor;
    std::optional<AirplaneDesign> airplane;
};

/// Reads design.json in every folder of `folder`, in the order of their names.
[[nodiscard]] kernel::Result<std::vector<ReadyDesign>> ReadDesigns(const std::filesystem::path& folder);

/// The design from the text of its design.json. It has no `parts` and no `licenseFile`, which only
/// exist beside that file.
[[nodiscard]] kernel::Result<ReadyDesign> ParseDesign(const std::string& data);

/// What a user can change in a design without a new shape.
struct DesignChange {
    std::vector<MassItem> masses; // In the axes of flight: X forward, Y left, Z up
    /// The number of motors stays. So do the test values of the propeller, until its diameter, pitch or
    /// blades change and its pitch is known.
    ElectricDrive drive;
    double cruiseMs = 0.0;    // Of an airplane
    double otherPowerW = 0.0; // Camera, receiver and so on
};

[[nodiscard]] DesignChange ValuesOf(const ReadyDesign& design);
/// The new text for `data`. Fails when the design would make no sense.
[[nodiscard]] kernel::Result<std::string> ChangeDesign(const std::string& data, const DesignChange& change);

struct NamedShape {
    std::string name;
    kernel::Shape shape;
};

/// Turns a part of the design, after PlacePart, into the axes of flight: X forward, Y left, Z up.
[[nodiscard]] kernel::Result<kernel::Shape> TurnToFlight(const ReadyDesign& design, const kernel::Shape& part);
/// The center of gravity in those axes, in mm.
[[nodiscard]] kernel::Vec3 CenterInFlight(const ReadyDesign& design);
/// The wings, the tail and the fuselage of an airplane, in those axes.
[[nodiscard]] kernel::Result<std::vector<NamedShape>> MakeAirplaneBodies(const ReadyDesign& design);

} // namespace spark3d::aircraft
