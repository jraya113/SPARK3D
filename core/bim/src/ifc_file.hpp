#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "step_file.hpp"

#include <string>

namespace spark3d::bim {

/// The document as an IFC4 file.
[[nodiscard]] std::string WriteIfc(const IfcDocument& document);

/// Reads IFC2x3, IFC4 and IFC4.3. What could not be read is in the notes of the document.
[[nodiscard]] Result<IfcDocument> ReadIfc(const StepFile& step);

// What IFC has no place for. The writer puts it into property sets with these names.
inline constexpr const char* kOwnSet = "SPARK3D_Element";
inline constexpr const char* kPropertiesSet = "SPARK3D_Properties";
inline constexpr const char* kOwnMethod = "SPARK3D"; // Of measuring. Such quantities are for other programs only.

// How the files of this program name it in their header, and how those of earlier versions did.
inline constexpr const char* kProgram = "Spark Designer";
inline constexpr const char* kEarlierProgram = "SPARK3D";

} // namespace spark3d::bim
