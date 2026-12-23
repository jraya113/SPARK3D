#pragma once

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

/// Understands "1.5", "10 mm", "1/2 in", "1 1/2" and "width + 3 mm". Numbers without a unit are in
/// `unit`. In a formula with parameters they stay as they are, because "width * 2" has no unit there.
[[nodiscard]] std::optional<TypedLength> ParseLength(std::string_view typed, LengthUnit unit);

} // namespace spark3d::document
