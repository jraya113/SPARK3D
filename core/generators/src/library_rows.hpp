#pragma once

// Helpers to write the tables of the library.
#include "library_tables.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

inline constexpr double kMmPerInch = 25.4;
using RowValues = std::vector<double>;
using RowMaker = std::function<kernel::Result<kernel::Shape>(const RowValues&, double)>;

/// "4.5", without zeros at the end.
inline std::string Short(double value) {
    std::string text = std::to_string(std::round(value * 1.0e4) / 1.0e4);
    text.erase(text.find_last_not_of('0') + 1);
    return text.back() == '.' ? text.substr(0, text.size() - 1) : text;
}
/// "1-1/4", or decimals for what is no fraction of an inch.
inline std::string InchName(double inches) {
    for (long under = 1; under <= 64; under *= 2) {
        const double over = inches * static_cast<double>(under);
        if (std::abs(over - std::round(over)) < 0.02) {
            const long all = std::lround(over);
            const std::string rest = std::to_string(all % under) + "/" + std::to_string(under);
            return all < under ? rest : std::to_string(all / under) + (under == 1 ? "" : "-" + rest);
        }
    }
    return Short(inches);
}
/// "20 x 47 x 14 mm"
inline std::string SizeNote(std::initializer_list<double> values) {
    std::string out;
    for (const double value : values) {
        out += (out.empty() ? "" : " x ") + Short(value);
    }
    return out + " mm";
}
inline std::string InchNote(std::initializer_list<double> values) {
    std::string out;
    for (const double value : values) {
        out += (out.empty() ? "" : " x ") + InchName(value);
    }
    return out + " in";
}
/// Inches to the mm that the makers of parts want.
inline RowValues InMm(RowValues values) {
    std::transform(values.begin(), values.end(), values.begin(), [](double value) { return value * kMmPerInch; });
    return values;
}

inline LibraryFamily NewFamily(std::string id, std::string name, std::string standard, LibraryGroup group, bool inch,
                               std::vector<LibrarySize> sizes, RowMaker make, bool anyLength = false) {
    return {std::move(id), std::move(name), std::move(standard), group, inch, anyLength, std::move(sizes), std::move(make), {}};
}

} // namespace spark3d::generators::tables
