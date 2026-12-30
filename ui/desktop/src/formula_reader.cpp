#include "formula_reader.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

std::optional<QString> FormulaReader::Shown(const QString& formula, document::LengthUnit unit) const {
    const std::string stored = formula.toStdString();
    const auto shown = document::ShownFormula(stored, unit, kindOf_);
    if (!shown) {
        return std::nullopt;
    }
    const auto before = evaluate_ ? evaluate_(formula) : std::nullopt;
    if (!before) {
        return QString::fromStdString(*shown); // There is no value that could change.
    }
    // The text is read again when the user leaves the field, and must not change the size then.
    for (const auto& text : {*shown, stored, "(" + stored + ") mm"}) {
        const auto again = document::ParseLength(text, unit, kindOf_);
        const auto after = again ? evaluate_(QString::fromStdString(again->formula)) : std::nullopt;
        if (after && std::abs(*before - *after) <= 1.0e-9 * std::max(1.0, std::abs(*before))) {
            return QString::fromStdString(text);
        }
    }
    return std::nullopt;
}

} // namespace spark3d::ui::desktop
