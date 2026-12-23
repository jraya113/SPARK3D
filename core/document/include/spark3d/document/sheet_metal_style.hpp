#pragma once

#include "spark3d/document/command_session.hpp"

#include <array>
#include <functional>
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
/// Handbook, 28th edition, for bends of 90 degrees. They hold for every thickness: only the ratio of
/// radius and thickness could change them, and the radius follows the thickness. The bend radius is the
/// thickness. For aluminum over 6 mm it is twice that, the least that EN 485-2 gives for soft
/// EN AW-5754 at 90 degrees.
[[nodiscard]] std::vector<SheetMetalStyle> CommonSheetMetalStyles();

/// The rule of the document, or nothing when it has none.
[[nodiscard]] std::optional<SheetMetalStyle> SheetMetalStyleOf(const ICommandSession& session);

/// A rule, and whether it is the one of the document, so that formulas can name its parameters.
struct SheetRule {
    SheetMetalStyle style;
    bool isOfDocument = false;
};

/// The rule that counts for sheets with a thickness of their own: the one of the document, or else the
/// common one for this material, or else the first common one.
[[nodiscard]] SheetRule SheetRuleFor(const ICommandSession& session, std::string_view material = {});

/// A value of a sheet, and the formula that it comes from. The formula is empty for a plain number.
struct SheetValue {
    std::string formula;
    double value = 0.0;
};
using FormulaValue = std::function<std::optional<double>(const std::string&)>;

/// What one of kSheetMetalParameters is for a sheet with this thickness. The formula names the
/// parameter when the sheet follows the rule of the document, or when the thickness does not matter for it.
[[nodiscard]] std::optional<SheetValue> SheetValueFor(const SheetRule& rule, const char* parameter, const SheetValue& thickness,
                                                      const FormulaValue& evaluate);

/// The two are the same number or the same formula.
[[nodiscard]] bool IsSameSheetValue(const SheetValue& a, const SheetValue& b);

/// A value of a feature that follows the thickness of its sheet.
struct SheetFollower {
    std::string featureId;
    std::string parameter;
    SheetValue value;
};

/// What changes in the folds of a sheet when `before`, the feature that made it, becomes `after`, and
/// the rule `was` becomes `now`: their radius, reliefs and corners, unless they have a value of their own.
[[nodiscard]] std::vector<SheetFollower> FoldsThatFollow(const std::vector<FeatureNode>& features, const FeatureNode& before,
                                                         const FeatureNode& after, const SheetRule& was, const SheetRule& now,
                                                         const FormulaValue& evaluate);

/// The same for the values of the sheet itself, for when only its thickness was set.
[[nodiscard]] std::vector<SheetFollower> SheetValuesThatFollow(const FeatureNode& before, const FeatureNode& after, const SheetRule& rule,
                                                               const FormulaValue& evaluate);

/// This feature makes a sheet and sets its thickness.
[[nodiscard]] bool MakesSheet(const FeatureNode& feature);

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
