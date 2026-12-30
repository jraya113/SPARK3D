#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace spark3d::document {

class ICommandSession;
struct DocumentState;
struct CommandResult;

/// How lengths are shown and typed. The model itself is always in millimeters.
enum class LengthUnit { Millimeter,
                        Inch };

/// The record of a session that holds the unit.
inline constexpr std::string_view kLengthUnitRecord = "lengthUnit";

[[nodiscard]] double MillimetersIn(LengthUnit unit);
/// "mm" or "in"
[[nodiscard]] const char* SymbolOf(LengthUnit unit);

/// The unit that the document keeps. Undo takes a change back.
[[nodiscard]] LengthUnit UnitOf(const ICommandSession& session);
/// Of a document or part that is only read.
[[nodiscard]] LengthUnit UnitOf(const std::map<std::string, std::string>& records);
CommandResult SetUnit(ICommandSession& session, LengthUnit unit);
/// For a document that is still being put together.
void SetUnit(DocumentState& state, LengthUnit unit);

/// How many digits after the point show this length well: all of them for a 64th of an inch.
[[nodiscard]] int DecimalsFor(double mm, LengthUnit unit, int decimalsInMm = 3);

/// A length as it was typed.
struct TypedLength {
    std::string formula;    // Gives millimeters
    bool isLinked = false; // It names parameters, so the formula has to be kept
    bool hasUnits = false; // Units were typed with the numbers
};

enum class ValueKind { Length,
                       Angle, // Degrees
                       Number };

/// What a parameter in a formula is. Without this, every parameter counts as a length.
using KindOfName = std::function<ValueKind(std::string_view name)>;

/// Understands "1.5", "10 mm", "1/2 in", "1 1/2" and "width + 3 mm". Numbers without a unit are in `unit`,
/// also in a formula where a length has to be: the 1 in "width + 1", but not the 2 in "width * 2".
[[nodiscard]] std::optional<TypedLength> ParseLength(std::string_view typed, LengthUnit unit, const KindOfName& kindOf = {});

/// A formula that gives millimeters, as someone who works in `unit` would type it: "width + 25.4" is "width + 1 in"
/// in inches. ParseLength understands the text again. Nothing for a formula without a parameter, whose value says it all.
[[nodiscard]] std::optional<std::string> ShownFormula(std::string_view formula, LengthUnit unit, const KindOfName& kindOf = {});

} // namespace spark3d::document
