#pragma once

#include "spark3d/bim/family_editor.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

/// Pure C++20 starter built-in parametric family content library (zero Qt).
/// Ships 18 ready-to-use architectural, structural, and MEP `FamilyDefinition` entries.
class BuiltInFamilyCatalog {
public:
    [[nodiscard]] static std::vector<FamilyDefinition> AllFamilies();
    [[nodiscard]] static std::vector<FamilyDefinition> ByCategory(IfcElementType category);
    [[nodiscard]] static std::optional<FamilyDefinition> FindById(const std::string& familyId);
};

} // namespace spark3d::bim
