#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Types of walls, floors, roofs, doors and other parts, with their layers. A change of a type changes all its parts.
namespace spark3d::bim {

/// True for walls, floors and roofs, which are made of layers and have only a thickness
[[nodiscard]] bool HasLayers(IfcElementType type) noexcept;
/// True when the parts of this kind get sizes from their type
[[nodiscard]] bool HasTypeSizes(IfcElementType type) noexcept;

/// The materials of the layers as one text, such as "Brick + Mineral Wool", each one only once
[[nodiscard]] std::string MaterialOf(const std::vector<TypeLayer>& layers);
[[nodiscard]] double ThicknessOf(const std::vector<TypeLayer>& layers);
/// Gives the type these layers, and the thickness and the material that follow from them. Without layers it keeps its own.
void SetLayers(IfcFamilyType& type, std::vector<TypeLayer> layers);

/// How well the layers keep the heat, in m2 K/W, without the air on both sides. 0 when a material is not in the library of
/// materials or has no value there.
[[nodiscard]] double HeatResistanceOf(const std::vector<TypeLayer>& layers);
/// W/(m K) from the library of materials. Plain words such as "Masonry" or "Insulation" count as a usual material of that kind.
[[nodiscard]] std::optional<double> ConductivityOf(const std::string& material);

/// What is wrong with the type, or nothing
[[nodiscard]] std::string ProblemOf(const IfcFamilyType& type);

/// Gives beams or columns this steel section, turned around their line by `turn` degrees, and the plain type for it, such as
/// "Beam IPE 200, Steel S235". Beams keep their upper side and columns their middle. An empty section makes them rectangles
/// again. Fails for other parts, and then nothing has changed.
Result<bool> GiveSection(IfcDocument& building, const std::vector<std::string>& ids, const SteelSection& section, double turn);

[[nodiscard]] std::string NewTypeId(const IfcDocument& building);
[[nodiscard]] int PartsOfType(const IfcDocument& building, std::string_view typeId);

/// Makes the parts ones of this type, with its material and sizes. A floor keeps its upper side, a roof its lower side, and
/// all other parts their middle. Fails when a part is of another kind, or when a door no longer fits, and then nothing has changed.
Result<bool> ApplyType(IfcDocument& building, const std::vector<std::string>& ids, const std::string& typeId);

/// Adds the type, or changes it and all its parts. When a part cannot follow, nothing changes.
Result<bool> StoreType(IfcDocument& building, const IfcFamilyType& type);

/// After the material or a size of parts was changed by hand: gives each one that no longer fits its type the plain type
/// for what it is now, such as "Wall 200 mm, Brick".
void FitTypes(IfcDocument& building, const std::vector<std::string>& ids);

/// Fails while parts have this type.
Result<bool> RemoveType(IfcDocument& building, const std::string& typeId);

} // namespace spark3d::bim
