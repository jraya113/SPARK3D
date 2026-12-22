#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The sheet metal definition of a body, read from its feature history.
struct SheetMetalBody {
    std::string bodyId;
    double widthMm = 0.0;
    double lengthMm = 0.0;
    kernel::Vec3 origin{};
    sheetmetal::SheetMetalRule rule{};
    std::vector<sheetmetal::FlangeSpec> flanges;
    /// Name of the first other feature that changed the body's shape, such as a hole. A flat
    /// pattern would leave it out. Empty when there is none.
    std::string otherFeature;
    bool wasMoved = false; // By an assembly constraint
};

/// Fails when `bodyId` does not start with a sheet metal face.
[[nodiscard]] kernel::Result<SheetMetalBody> DescribeSheetMetalBody(
    const std::vector<FeatureNode>& features, std::string_view bodyId);

} // namespace spark3d::document
