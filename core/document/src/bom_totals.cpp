#include "spark3d/document/bom_totals.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::document {

namespace {

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

std::string Trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    return first == std::string_view::npos ? std::string() : std::string(text.substr(first, text.find_last_not_of(" \t") - first + 1));
}

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// Where the fraction starts, or npos. "1,234.50" and "1.234,50" mean the same, "1,234" is a thousand, "1,5" is not.
std::size_t FractionIn(std::string_view number) {
    const auto dot = number.rfind('.');
    const auto comma = number.rfind(',');
    if (dot != std::string_view::npos && comma != std::string_view::npos) {
        return std::max(dot, comma);
    }
    const auto last = dot != std::string_view::npos ? dot : comma;
    if (last == std::string_view::npos || number.find(number[last]) != last) {
        return std::string_view::npos;
    }
    const bool isThousand = number[last] == ',' && number.size() - last == 4 && number.front() != '0';
    return isThousand ? std::string_view::npos : last;
}

std::optional<double> ValueOf(std::string_view number) {
    const auto fraction = FractionIn(number);
    std::string plain;
    for (std::size_t i = 0; i < number.size(); ++i) {
        if (IsDigit(number[i])) {
            plain += number[i];
        } else if (i == fraction) {
            plain += '.';
        }
    }
    std::istringstream in(plain);
    in.imbue(std::locale::classic());
    double value = 0.0;
    return in >> value && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

struct Quantity {
    double value = 0.0;
    std::string before;
    std::string after;
};

/// The only number in a text, and what stands around it.
std::optional<Quantity> QuantityIn(std::string_view text) {
    const auto isDigit = [](char c) { return IsDigit(c); };
    const auto digit = std::find_if(text.begin(), text.end(), isDigit);
    if (digit == text.end()) {
        return std::nullopt;
    }
    auto start = static_cast<std::size_t>(digit - text.begin());
    if (start > 0 && (text[start - 1] == '.' || text[start - 1] == ',')) {
        --start; // ".50"
    }
    std::size_t end = start;
    for (std::size_t i = start; i < text.size() && (IsDigit(text[i]) || text[i] == '.' || text[i] == ','); ++i) {
        end = IsDigit(text[i]) ? i + 1 : end;
    }
    const auto rest = text.substr(end);
    const auto value = ValueOf(text.substr(start, end - start));
    const std::string before = Trimmed(text.substr(0, start));
    if (!value || std::any_of(rest.begin(), rest.end(), isDigit) || before.find('-') != std::string::npos) {
        return std::nullopt;
    }
    return Quantity{*value, before, Trimmed(rest)};
}

void Add(Money& sum, const Money& more, int times) {
    for (const auto& [currency, value] : more) {
        sum[currency] += times * value;
    }
}

} // namespace

std::optional<Money> MoneyIn(std::string_view text) {
    const auto found = QuantityIn(text);
    if (!found) {
        return std::nullopt;
    }
    return Money{{Currency{found->before, found->after}, found->value}};
}

std::string TextOf(const Money& money) {
    Money sums = money;
    if (const auto plain = sums.find(Currency{}); plain != sums.end() && sums.size() == 2) {
        const double value = plain->second;
        sums.erase(plain);
        sums.begin()->second += value;
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(2);
    for (const auto& [currency, value] : sums) {
        const bool isWord = !currency.before.empty() && std::isalpha(static_cast<unsigned char>(currency.before.back())) != 0;
        out << (out.tellp() > 0 ? " + " : "") << currency.before << (isWord ? " " : "") << std::round(value * 100.0) / 100.0 << (currency.after.empty() ? "" : " ")
            << currency.after;
    }
    return out.str();
}

std::optional<double> MassKgIn(std::string_view text) {
    const auto found = QuantityIn(text);
    if (!found || !found->before.empty()) {
        return std::nullopt;
    }
    const std::string unit = Lower(found->after);
    for (const auto& [name, kg] : {std::pair{"", 1.0}, {"kg", 1.0}, {"g", 0.001}, {"lb", 0.45359237}, {"lbs", 0.45359237}, {"oz", 0.028349523125}}) {
        if (unit == name) {
            return found->value * kg;
        }
    }
    return std::nullopt;
}

const std::string* CostColumn(const BomSettings& settings) {
    const auto isCost = [](const std::string& column) {
        const std::string name = Lower(column);
        return name.find("total") == std::string::npos && (name.find("cost") != std::string::npos || name.find("price") != std::string::npos);
    };
    const auto found = std::find_if(settings.columns.begin(), settings.columns.end(), isCost);
    return found == settings.columns.end() ? nullptr : &*found;
}

BomCost CostOfOne(const BomRow& row, const BomSettings& settings, const std::string& column) {
    if (auto own = MoneyIn(settings.Cell(row.line, column))) {
        return {std::move(*own), 0};
    }
    return row.children.empty() ? BomCost{{}, 1} : TotalCost(row.children, settings, column);
}

BomCost TotalCost(const std::vector<BomRow>& rows, const BomSettings& settings, const std::string& column) {
    BomCost total;
    for (const auto& row : rows) {
        const auto one = CostOfOne(row, settings, column);
        Add(total.sum, one.sum, row.line.count);
        total.without += one.without;
    }
    return total;
}

Money Times(const Money& money, int count) {
    Money all;
    Add(all, money, count);
    return all;
}

} // namespace spark3d::document
