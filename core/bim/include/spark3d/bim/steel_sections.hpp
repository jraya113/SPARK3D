#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <array>
#include <map>
#include <string>

/// Sections of steel beams and columns. The standard ones come from core/bim_engines, see profile_catalog.hpp.
namespace spark3d::bim {

/// What is wrong with the edges, or nothing
[[nodiscard]] std::string ProblemOf(const SteelSection& section);

/// Width and height in meters, before it is turned
[[nodiscard]] std::array<double, 2> SizeOf(const SteelSection& section);

/// What a section stands against. The axes go through its center of area: y lies across, z points up.
struct SectionValues {
    double area = 0.0; // m2
    double iy = 0.0;   // m4, against bending in the upright plane
    double iz = 0.0;   // m4, against bending to the side
    double iyz = 0.0;
    double torsion = 0.0; // m4, estimated from the thickness of the walls
    double wy = 0.0;      // m3, elastic
    double wz = 0.0;
    double centerY = 0.0; // Where the center of area is
    double centerZ = 0.0;

    /// Against bending in the weakest direction
    [[nodiscard]] double Least() const;
};
[[nodiscard]] SectionValues ValuesOf(const std::vector<std::vector<Vec3>>& edges);
[[nodiscard]] SectionValues RectangleValues(double width, double height);

/// The edges after they are turned counterclockwise
[[nodiscard]] std::vector<std::vector<Vec3>> Turned(std::vector<std::vector<Vec3>> edges, double degrees);

/// Gives the form of a beam or a column the section. A beam keeps its upper side and a column its middle. An empty section
/// makes a rectangle with this width and height.
void SetSection(PartForm& form, const SteelSection& section, double turn, double width, double height);

/// False after the part got other sizes than those of its section
[[nodiscard]] bool HasItsSection(const PartForm& form);

/// How the section of a beam lies in space
struct SectionFrame {
    Vec3 start{};
    Vec3 along{1.0, 0.0, 0.0};
    Vec3 side{0.0, 1.0, 0.0};
    Vec3 up{0.0, 0.0, 1.0};
    double length = 0.0;
};
/// With the turn of the section. The form needs a line with two ends.
[[nodiscard]] SectionFrame FrameOf(const PartForm& form);

[[nodiscard]] ElementMesh SectionShape(const PartForm& beam);

/// As short texts for a file, and back. Empty when the texts make no sense.
[[nodiscard]] std::map<std::string, std::string> TextOf(const SteelSection& section);
[[nodiscard]] SteelSection SectionFrom(const std::map<std::string, std::string>& texts);

} // namespace spark3d::bim
