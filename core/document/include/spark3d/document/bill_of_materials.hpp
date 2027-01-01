#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/project_properties.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::document {

/// A part of an assembly, with everything that is the same part.
struct BomLine {
    std::string name;
    std::string file; // Of a placed part. Empty for a body that was modeled in the document
    std::string material;
    bool mirrored = false; // The opposite hand of the part in the file
    int count = 0;         // In one of the assembly that holds it
    double volume = 0.0;   // Of one, in mm³
    double massKg = 0.0;   // Of one
    std::vector<std::string> bodies; // In the document. Empty below the first level
    std::vector<BomLine> children;   // When the part is an assembly
    double ownVolume = 0.0;          // Without the children
    double ownMassKg = 0.0;
    std::string partNumber{};    // What the file of the part says, see ProjectProperties
    std::string description{};   // The same
    std::string revision{};      // The same
    std::string configuration{}; // Of the part in the file, when it has several
    PropertyTexts properties{};  // Of the file of the part
    bool isFastener = false;     // A bolt, washer or nut that was made in the document
    bool isWeld = false;         // All welds with the same filler together. `volume` and `massKg` are their sum
};

/// Ends the part number of an opposite hand, so that nobody makes or orders the wrong one.
inline constexpr char kOppositeHand[] = "-MIR";

/// Two lines that belong together.
[[nodiscard]] bool IsSamePart(const BomLine& a, const BomLine& b);

/// In kg/m³. `part` is the placed part that has the material, or null for a body of the document.
using DensityOf = std::function<double(const std::string& material, const ComponentPart* part)>;

/// The parts of the document in the order in which they were added. `material` is that of the bodies
/// modeled in it, unless they have one of their own. A placed part has the material of its own file, or `fallback` without one.
[[nodiscard]] std::vector<BomLine> BillOfMaterials(const ICommandSession& session, const std::string& material,
                                                   const std::string& fallback, const DensityOf& density);

/// The same without the levels: the single parts of all assemblies, with how many there are in all.
[[nodiscard]] std::vector<BomLine> PartsOnly(const std::vector<BomLine>& lines);

[[nodiscard]] double TotalMassKg(const std::vector<BomLine>& lines);

} // namespace spark3d::document
