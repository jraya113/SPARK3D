#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/sheetmetal/sheet_motion.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

class ICommandSession;

/// The sheet metal rule that a body was made with, also after it was split, moved or mirrored.
/// Nothing when it was not made as sheet metal, such as an imported part.
[[nodiscard]] std::optional<sheetmetal::SheetMetalRule> FindSheetMetalRule(
    std::span<const FeatureNode> features, std::string_view bodyId);

/// The feature that made the sheet of this body, or null.
[[nodiscard]] const FeatureNode* SheetMakerOf(std::span<const FeatureNode> features, std::string_view bodyId);

/// Unfolds a body. Each bend has the name of the feature that made it.
[[nodiscard]] kernel::Result<sheetmetal::FlatPattern> FlatPatternOf(
    const ICommandSession& session, std::string_view bodyId);

/// Where the first fold of a flange or hem goes, also of one that is not in the history yet.
[[nodiscard]] kernel::Result<sheetmetal::FoldPath> FoldPathOf(const ICommandSession& session, const FeatureNode& feature);

/// The straight lines of a sketch feature, in the model.
[[nodiscard]] std::vector<std::pair<kernel::Vec3, kernel::Vec3>> LinesOf(const FeatureNode& sketch);

/// The shape of an own punch around its center, which is the first loose point of the sketch or else
/// the middle of the outline. Nothing when the sketch is not closed.
[[nodiscard]] std::vector<kernel::ProfileCurve> PunchOutline(const SketchData& sketch);

/// The same body on its way to the flat sheet.
[[nodiscard]] kernel::Result<sheetmetal::SheetMotion> UnfoldingOf(
    const ICommandSession& session, std::string_view bodyId);

} // namespace spark3d::document
