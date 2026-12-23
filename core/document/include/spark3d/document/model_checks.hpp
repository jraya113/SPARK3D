#pragma once

#include "spark3d/document/command_session.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// What a company asks of its models.
enum class CheckKind { Healthy,     // No feature with an error, no damaged body
                       Closed,      // Bodies are solids, not surfaces or meshes
                       HasMaterial, // Somebody chose a material
                       HasProperty, // `text` is the name of a property that must be filled in
                       HoleSizes,   // `text` lists the allowed diameters, such as "3 3.3 4 4.2 5"
                       LeastHole,   // `value` is the smallest diameter
                       DeepestHole, // `value` is the largest depth in diameters
                       InnerRadius, // `value` is the smallest radius in inner corners, for a mill
                       FitsInto,    // `text` is the largest size, such as "400 x 300 x 200"
                       MostMass,    // `value` in kg
                       Formula };   // `text` must be true, such as "width > 2 * depth"

struct ModelCheck {
    CheckKind kind = CheckKind::Healthy;
    double value = 0.0;
    std::string text;
    std::string message; // What to say when it fails. Empty for the usual text
    bool isOn = true;
    bool isError = true; // Otherwise only a warning
    bool operator==(const ModelCheck&) const = default;
};

struct CheckFinding {
    std::size_t check = 0; // Its place in the list
    std::string text;
    std::string bodyId;    // Or empty
    std::string featureId; // Or empty
    std::vector<std::string> faceIds;
    std::vector<std::string> edgeIds;
};

/// What the program checks as long as nobody chose something else.
[[nodiscard]] std::vector<ModelCheck> UsualChecks();
/// JSON text, to hand the checks on to others.
[[nodiscard]] std::string SerializeChecks(const std::vector<ModelCheck>& checks);
[[nodiscard]] kernel::Result<std::vector<ModelCheck>> ParseChecks(std::string_view text);

struct CheckSources {
    std::function<std::string(const std::string& bodyId)> materialOf{}; // Empty text when none was chosen
    std::function<double(const std::string& bodyId)> densityOf{};       // kg/m3
};
/// Runs every check that is on. Lengths in the checks are in mm.
[[nodiscard]] std::vector<CheckFinding> RunChecks(const ICommandSession& session, const std::vector<ModelCheck>& checks, const CheckSources& sources);

} // namespace spark3d::document
