#pragma once

#include "spark3d/document/command_session.hpp"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

// The sheet metal rule of a part. Its values are parameters of the document, and the sheets have
// formulas with them, so that a change of the rule changes every sheet that follows it.

inline constexpr char kSheetThickness[] = "SheetThickness";
inline constexpr char kSheetBendRadius[] = "SheetBendRadius";
inline constexpr char kSheetKFactor[] = "SheetKFactor";
inline constexpr char kSheetReliefWidth[] = "SheetReliefWidth";
inline constexpr char kSheetReliefDepth[] = "SheetReliefDepth";
inline constexpr char kSheetCornerSize[] = "SheetCornerSize";
inline constexpr char kSheetGap[] = "SheetGap"; // Between walls at a corner, and at rips and seams

/// In the order in which one can use another.
inline constexpr std::array kSheetMetalParameters{kSheetThickness,   kSheetBendRadius,  kSheetKFactor, kSheetReliefWidth,
                                                  kSheetReliefDepth, kSheetCornerSize, kSheetGap};

struct SheetMetalStyle {
    std::string name;
    std::string material; // Its name in the material library. Empty for any
    /// The formula of each of kSheetMetalParameters, in mm, such as "SheetThickness * 1.5".
    std::map<std::string, std::string> values;
    int relief = 1;       // A sheetmetal::BendReliefType
    int cornerRelief = 0; // A sheetmetal::CornerRelief

    bool operator==(const SheetMetalStyle&) const = default;
};

/// Rules that come with the program. The K-factors for a material are those of Machinery's
/// Handbook, 28th edition, for bends of 90 degrees.
[[nodiscard]] std::vector<SheetMetalStyle> CommonSheetMetalStyles();

/// The rule of the document, or nothing when it has none.
[[nodiscard]] std::optional<SheetMetalStyle> SheetMetalStyleOf(const ICommandSession& session);

/// Gives the document this rule, in one undo step. With `allSheets`, the sheets that have values of
/// their own follow it too.
CommandResult UseSheetMetalStyle(ICommandSession& session, const SheetMetalStyle& style, bool allSheets);

/// The features that make a sheet with values of their own.
[[nodiscard]] std::vector<FeatureNode> SheetsWithoutStyle(const ICommandSession& session);

/// The thickness of this body follows the rule of the document.
[[nodiscard]] bool FollowsSheetMetalStyle(const std::vector<FeatureNode>& features, std::string_view bodyId);

/// For the rules that a user keeps outside of documents. Reads nothing from a text that is no rule.
[[nodiscard]] std::string WriteSheetMetalStyles(const std::vector<SheetMetalStyle>& styles);
[[nodiscard]] std::vector<SheetMetalStyle> ReadSheetMetalStyles(std::string_view text);

} // namespace spark3d::document
