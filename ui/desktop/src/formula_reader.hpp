#pragma once

#include "spark3d/document/length_unit.hpp"

#include <QString>

#include <concepts>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace spark3d::ui::desktop {

/// Works out the formulas that the user types into number fields. It can also tell what the parameters in them
/// are, so that a plain number beside a length counts in the unit of the document.
class FormulaReader {
public:
    using Evaluate = std::function<std::optional<double>(const QString&)>;

    FormulaReader() = default;
    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, FormulaReader> && std::constructible_from<Evaluate, Function>)
    FormulaReader(Function evaluate, document::KindOfName kindOf = {})
        : evaluate_(std::move(evaluate)),
          kindOf_(std::move(kindOf)) {}

    /// Millimeters or degrees, or nothing when the formula cannot be used.
    [[nodiscard]] std::optional<double> operator()(const QString& formula) const { return evaluate_(formula); }
    explicit operator bool() const { return static_cast<bool>(evaluate_); }

    [[nodiscard]] const document::KindOfName& KindOf() const { return kindOf_; }

    /// What to show for a formula that gives millimeters: "width + 1 in" for "width + 25.4". Nothing when the
    /// formula names no parameter, because then it is just a number, or when no text would keep the value.
    [[nodiscard]] std::optional<QString> Shown(const QString& formula, document::LengthUnit unit) const;

private:
    Evaluate evaluate_;
    document::KindOfName kindOf_;
};

} // namespace spark3d::ui::desktop
