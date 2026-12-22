#pragma once

#include "spark3d/aircraft/airplane_flight.hpp"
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
    double cruiseMs = 12.0;
    /// `air` is empty. AnalyzeAirplane fills it for `centerOfGravity`.
    Airplane airplane;
};

/// An aircraft to start from, with its data for a flight. Either a drone or an airplane.
struct ReadyDesign {
    std::string id; // The name of its folder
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

} // namespace spark3d::aircraft
