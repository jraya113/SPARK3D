#include "formula_reader.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

std::optional<QString> FormulaReader::Shown(const QString& formula, document::LengthUnit unit) const {
    const auto shown = document::ShownFormula(formula.toStdString(), unit, kindOf_);
    if (!shown) {
        return std::nullopt;
    }
    // The text is read again when the user leaves the field, and must not change the size then.
    const auto again = document::ParseLength(*shown, unit, kindOf_);
    const auto before = evaluate_ ? evaluate_(formula) : std::nullopt;
    const auto after = again && evaluate_ ? evaluate_(QString::fromStdString(again->formula)) : std::nullopt;
    const bool isSame = before && after && std::abs(*before - *after) <= 1.0e-9 * std::max(1.0, std::abs(*before));
    return isSame ? QString::fromStdString(*shown) : formula;
}

} // namespace spark3d::ui::desktop
