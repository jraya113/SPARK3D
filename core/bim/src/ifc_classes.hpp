#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>
#include <string>
#include <string_view>

/// The kinds of object in IFC beside those that SPARK3D makes itself. A part from another program keeps its kind as a text
/// such as "IFCVALVE" or "IFCVALVE.ISOLATING".
namespace spark3d::bim {

struct StepValue;

/// The kind for a part that was read, or an empty text when SPARK3D writes this kind for `type` anyway
[[nodiscard]] std::string ClassOf(std::string_view entity, const std::vector<StepValue>& values, IfcElementType type);
/// The same for the type of parts, where `entity` is the kind of its parts
[[nodiscard]] std::string TypeClassOf(std::string_view entity, const std::vector<StepValue>& values, IfcElementType type);

/// The kinds of object that the model knows. Every other object becomes a generic one.
[[nodiscard]] bool IsKnownEntity(std::string_view entity);
[[nodiscard]] IfcElementType TypeFor(std::string_view entity);
/// The kind that the part has in a file, without what is behind the point
[[nodiscard]] std::string ClassOf(const IfcElement& part);

/// The kind of a group: IFCSYSTEM, IFCZONE and others that IFC4 knows
[[nodiscard]] std::string GroupClassOf(std::string_view entity, const std::vector<StepValue>& values);
/// What comes behind the name and description of such a group, with a comma in front
[[nodiscard]] std::string AfterGroupName(std::string_view ifcClass);

/// Without the part behind the point
[[nodiscard]] std::string_view EntityOf(std::string_view ifcClass);
/// What comes behind the tag of such an object in IFC4, with a comma in front. Nothing when IFC4 does not know the kind.
[[nodiscard]] std::optional<std::string> AfterTag(std::string_view ifcClass);
/// What comes behind the kind name ("ElementType") of the type of such objects
[[nodiscard]] std::optional<std::string> AfterTypeName(std::string_view ifcClass);

} // namespace spark3d::bim
