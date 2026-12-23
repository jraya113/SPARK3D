#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/sheetmetal/sheet_motion.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace spark3d::document {

class ICommandSession;

/// The sheet metal rule that a body was made with, also after it was split, moved or mirrored.
/// Nothing when it was not made as sheet metal, such as an imported part.
[[nodiscard]] std::optional<sheetmetal::SheetMetalRule> FindSheetMetalRule(
    const std::vector<FeatureNode>& features, std::string_view bodyId);

/// Unfolds a body. Each bend has the name of the feature that made it.
[[nodiscard]] kernel::Result<sheetmetal::FlatPattern> FlatPatternOf(
    const ICommandSession& session, std::string_view bodyId);

/// The same body on its way to the flat sheet.
[[nodiscard]] kernel::Result<sheetmetal::SheetMotion> UnfoldingOf(
    const ICommandSession& session, std::string_view bodyId);

} // namespace spark3d::document
