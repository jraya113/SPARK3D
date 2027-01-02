#pragma once

#include "spark3d/io/io_types.hpp"

#include <Interface_InterfaceModel.hxx>
#include <TDF_Label.hxx>

#include <map>
#include <optional>
#include <set>
#include <string>

namespace spark3d::io {

/// The color of a part in an XCAF document. A part whose faces have several colors gets the one that
/// covers the most of it.
[[nodiscard]] std::optional<ColorRGBA> ColorOfPart(const TDF_Label& part);
void SetColorOfPart(const TDF_Label& part, const ColorRGBA& color);

/// What a STEP file says about the materials of its parts
struct WrittenMaterials {
    std::set<std::string> names;
    std::map<std::string, std::string> ofProducts; // By the name of the product. One with several is not in here.
};
/// Open CASCADE 8.0 takes every property of a part for its material, also its revision or its notes, and the last one counts.
[[nodiscard]] WrittenMaterials ReadMaterials(const opencascade::handle<Interface_InterfaceModel>& file);

/// Puts the name of its material into `node`, when the document has one. `written` is what the file says, or null.
void ReadMaterialOfPart(const TDF_Label& part, const WrittenMaterials* written, AssemblyNode& node);
/// The densities of materials in kg/m3, by name. Open CASCADE 8.0 reads them without their unit. A name
/// with several densities is not in here.
[[nodiscard]] std::map<std::string, double> ReadDensities(const opencascade::handle<Interface_InterfaceModel>& file);
/// Open CASCADE 8.0 writes a unit that is no density.
void CorrectWrittenDensities(const opencascade::handle<Interface_InterfaceModel>& file);
void SetMaterialOfPart(const TDF_Label& part, const AssemblyNode& node);

} // namespace spark3d::io
