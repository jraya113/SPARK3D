#pragma once

#include "spark3d/document/command_session.hpp"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

/// The bodies that have a material of their own, by ID, with its name. All others have the material
/// of the document. A placed part has the material of its file, so it is never in here.
[[nodiscard]] std::map<std::string, std::string> BodyMaterials(const ICommandSession& session);
[[nodiscard]] std::map<std::string, std::string> BodyMaterials(const std::map<std::string, std::string>& records);

/// Gives these bodies a material of their own, as one step for Undo. An empty name gives them that of
/// the document again.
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
