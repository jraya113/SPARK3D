#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

/// Where ducts and pipes meet, and the bends and branches that join them there
namespace spark3d::bim {

/// A duct or a pipe with a straight line. Not one of the fittings that are made here
[[nodiscard]] bool IsServiceRun(const IfcElement& part);

struct RunJoint {
    struct End {
        std::size_t run = 0;
        std::size_t end = 0; // 0 for the start of its line and 1 for the end
    };
    Vec3 at{};
    std::vector<End> ends;
    std::optional<std::size_t> through; // The run whose side they meet
};
/// All ends of ducts and pipes, also those that meet nothing. The numbers are places in `parts`.
[[nodiscard]] std::vector<RunJoint> RunJointsOf(const std::vector<IfcElement>& parts);

struct RunFittings {
    std::unordered_map<std::size_t, std::array<double, 2>> trims;           // How much shorter a run is at its two ends
    std::unordered_map<std::string, std::vector<IfcElement>> parts; // By the ID of the run that they belong to
};
[[nodiscard]] RunFittings FittingsOf(const std::vector<IfcElement>& parts, bool withParts);

/// The directions across a run: to its side, and up from it
struct RunAxes {
    Vec3 along{};
    Vec3 side{};
    Vec3 up{};
    double length = 0.0;
};
[[nodiscard]] RunAxes AxesOf(const PartForm& run);
/// The line of a duct or a pipe between its fittings, as it is drawn
[[nodiscard]] std::vector<Vec3> DrawnLine(const IfcElement& run);
/// A round duct, or a pipe that is as wide as it is high
[[nodiscard]] bool IsRound(IfcElementType type, const PartForm& run);

inline constexpr const char* kSolidVolume = "SolidVolume"; // The property of a fitting with the volume of its sheet or its wall in m3

} // namespace spark3d::bim
