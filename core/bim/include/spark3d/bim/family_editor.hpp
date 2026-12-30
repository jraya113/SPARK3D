#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spark3d::bim {

struct AssemblyLayer {
    std::string materialName;
    double thicknessM = 0.0;
    double rValuePerM = 0.0;      // Thermal resistance per meter
    double densityKgPerM3 = 0.0;
    double costPerM3 = 0.0;
};

struct LayeredAssembly {
    std::string name;
    std::vector<AssemblyLayer> layers;

    [[nodiscard]] double TotalThicknessM() const noexcept;
    [[nodiscard]] double TotalRValue() const noexcept;
    [[nodiscard]] double MassKgPerM2() const noexcept;
    [[nodiscard]] double CostPerM2() const noexcept;
};

struct FamilyDefinition {
    std::string familyId;
    std::string familyName;
    IfcElementType category = IfcElementType::Generic;
    std::map<std::string, double> parameters;
    std::map<std::string, std::string> formulas; // Derived param -> expression
    LayeredAssembly assembly{};
};

/// Pure headless C++20 Parametric Family Editor Engine (zero Qt).
/// Supports safe formula evaluation, multi-layer assemblies, live flex-testing,
/// and declarative `.sparkfam.json` persistence.
class BimFamilyEditor {
public:
    /// Safely evaluates an arithmetic expression with `+ - * / ( )`, `min(a,b)`, `max(a,b)`,
    /// and named parameter lookup from `params`.
    [[nodiscard]] static Result<double> EvaluateFormula(
        const std::string& expr,
        const std::map<std::string, double>& params);

    /// Evaluates all derived formulas in `def` and returns the flexed parameter map.
    [[nodiscard]] static Result<std::map<std::string, double>> FlexParameters(
        const FamilyDefinition& def);

    /// Pre-built multi-layer Brick + Air + Rigid Insulation + CMU exterior wall assembly.
    [[nodiscard]] static LayeredAssembly BuildDefaultExteriorWallAssembly();

    [[nodiscard]] static std::string SerializeFamilyJson(const FamilyDefinition& def);
    [[nodiscard]] static Result<FamilyDefinition> ParseFamilyJson(const std::string& jsonText);
    [[nodiscard]] static Result<bool> SaveFamilyFile(
        const FamilyDefinition& def,
        const std::filesystem::path& path);
    [[nodiscard]] static Result<FamilyDefinition> LoadFamilyFile(
        const std::filesystem::path& path);
};

} // namespace spark3d::bim
