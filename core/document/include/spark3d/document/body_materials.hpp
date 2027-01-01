#pragma once

#include "spark3d/document/command_session.hpp"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

/// The bodies that have a material of their own, by ID, with its name. All others have the material
/// of the document. A placed part has the material of its file, so it is never in here.
/// A weld has the material of its first part, unless it has been given another one.
/// Bolts, washers and nuts made in the document are of steel unless they have been given another material.
[[nodiscard]] std::map<std::string, std::string> BodyMaterials(const ICommandSession& session);
/// Only those that were chosen, from the records of a document.
[[nodiscard]] std::map<std::string, std::string> BodyMaterials(const std::map<std::string, std::string>& records);

/// What a standard part is made of, when nothing else is known.
inline constexpr char kStandardPartMaterial[] = "Steel, Mild";
/// The bolts, screws, washers and nuts that Bolted Joint, Fill Holes and Fastener have made.
[[nodiscard]] std::set<std::string> FastenerBodies(const ICommandSession& session);

/// Gives these bodies a material of their own, as one step for Undo. An empty name gives them that of
/// the document again, and a fastener that of a standard part.
CommandResult SetBodyMaterials(ICommandSession& session, const std::vector<std::string>& bodyIds, const std::string& material);

/// The same in the records of a document that is not open yet, for the bodies in `materials`.
void SetBodyMaterials(std::map<std::string, std::string>& records, const std::map<std::string, std::string>& materials);

/// Several bodies together, in mm and kg.
struct MassReport {
    double kg = 0.0;
    std::vector<std::string> withoutMass; // Bodies that are not closed. Nothing else counts them.
    double volume = 0.0;
    double area = 0.0;
    kernel::Vec3 center{};
    /// Moments of inertia around the X, Y and Z directions through the center, in kg·mm²
    std::array<double, 3> inertia{};
    /// The smallest, the middle and the largest moment, whatever way the bodies are turned
    std::array<double, 3> principal{};
};

/// `densityOf` gives the density of a body in kg/m³.
[[nodiscard]] kernel::Result<MassReport> MassOf(const ICommandSession& session, const std::vector<std::string>& bodyIds,
                                                const std::function<double(const std::string& bodyId)>& densityOf);

} // namespace spark3d::document
