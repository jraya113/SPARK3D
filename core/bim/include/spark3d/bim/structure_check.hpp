#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <vector>

/// Calculates the beams and columns of a building as a frame, with the loads of its floors.
namespace spark3d::bim {

enum class LoadRules {
    Eurocode, // 1.35 for the weight, 1.5 for the use and the wind
    American, // 1.2 and 1.6, and 1.0 for the wind
};

struct StructureLoads {
    double floorKpa = 2.0; // On all floors and flat roofs, besides their weight
    double windKn = 0.0;   // Altogether, from the side
    bool windAlongY = false;
    bool feetAreFixed = false;
    bool beamsAreHinged = false; // At their ends. Otherwise they are joined rigidly.
    LoadRules rules = LoadRules::Eurocode;
};

/// The largest values of all combinations of loads
struct MemberCheck {
    std::string id;
    std::string name;
    std::string section; // Such as "IPE 200" or "300 x 300 mm"
    std::string material;
    double lengthM = 0.0;
    double pushKn = 0.0; // Along the part, that shortens it
    double pullKn = 0.0;
    double momentKnm = 0.0;     // Bending upright, or around the first axis of a column
    double sideMomentKnm = 0.0; // Bending to the side
    double shearKn = 0.0;
    double sagMm = 0.0;     // Without the factors for safety. For columns, how far their top moves to the side
    double mostSagMm = 0.0; // A usual limit: 1/300 of the length, 1/150 for an arm
    /// Share of what the part can carry, with buckling. Nothing for materials that SPARK3D has no rule for.
    std::optional<double> use;
    double steelCm2 = 0.0; // Concrete: about how much reinforcement the tension side needs for the bending

    [[nodiscard]] bool IsRight() const { return use.value_or(0.0) <= 1.0 && sagMm <= mostSagMm; }
};

struct SupportForce {
    Vec3 at{};
    std::string part; // The ID of what stands there
    double downKn = 0.0; // With the factors for safety
    double upKn = 0.0;   // Lifts off
    double sideKn = 0.0;
    double momentKnm = 0.0;
};

struct StructureCheck {
    std::vector<MemberCheck> members; // The one that is used the most comes first.
    std::vector<SupportForce> supports;
    double weightKn = 0.0;   // Of the beams, the columns and the floors on them
    double floorKn = 0.0;    // The other load on the floors
    double onWallsKn = 0.0;  // Of both, what goes into walls
    std::vector<std::string> notes; // In sentences for the user
};

/// Fails when there are no beams and columns, or when they can move freely.
[[nodiscard]] Result<StructureCheck> CheckStructure(const IfcDocument& building, const StructureLoads& loads);

/// The strength in MPa that the check uses: the yield strength of steel, or the bending strength of wood with its factors for
/// safety. Nothing for other materials.
[[nodiscard]] std::optional<double> StrengthOf(const std::string& material);

} // namespace spark3d::bim
