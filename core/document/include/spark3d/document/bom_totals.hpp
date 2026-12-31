#pragma once

#include "spark3d/document/bom_settings.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// How a currency is written, such as "$" before the number or " EUR" after it. Both are empty without one.
struct Currency {
    std::string before;
    std::string after;

    auto operator<=>(const Currency&) const = default;
};

/// A sum for each currency, because the program knows no exchange rates.
using Money = std::map<Currency, double>;

/// Reads "12.50", "$1,234.50" or "12,50 EUR". Empty for a text that holds no number, or more than one.
[[nodiscard]] std::optional<Money> MoneyIn(std::string_view text);
/// With two digits after the point. Amounts without a currency count as the only one there is.
[[nodiscard]] std::string TextOf(const Money& money);

/// Reads "0.85", "850 g", "1.9 lb" or "30 oz". A number alone is in kg.
[[nodiscard]] std::optional<double> MassKgIn(std::string_view text);

/// The first column of the user that holds the cost of one piece, such as Cost or Unit Price. Null without one.
[[nodiscard]] const std::string* CostColumn(const BomSettings& settings);

struct BomCost {
    Money sum;
    int without = 0; // Rows that nobody gave a cost
};

/// The cost of one piece. An assembly without a cost of its own costs what its parts cost.
[[nodiscard]] BomCost CostOfOne(const BomRow& row, const BomSettings& settings, const std::string& column);
/// The cost of everything in these rows.
[[nodiscard]] BomCost TotalCost(const std::vector<BomRow>& rows, const BomSettings& settings, const std::string& column);
/// All pieces of a row.
[[nodiscard]] Money Times(const Money& money, int count);

} // namespace spark3d::document
