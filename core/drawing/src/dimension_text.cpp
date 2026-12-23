#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <locale>
#include <sstream>

namespace spark3d::drawing {

namespace {

constexpr int kMostDigits = 6;
constexpr double kInch = 25.4;
constexpr const char* kDegree = "\u00b0";
constexpr const char* kPlusMinus = "\u00b1";

/// With exactly so many digits after the point.
std::string Fixed(double value, int digits) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(std::clamp(digits, 0, kMostDigits)) << value;
    std::string out = text.str();
    if (out.front() == '-' && out.find_first_not_of("-0.") == std::string::npos) {
        out.erase(0, 1); // Not "-0.00"
    }
    return out;
}

std::string WithoutLeadingZero(std::string number) {
    const std::size_t start = number.front() == '-' ? 1 : 0;
    if (number.compare(start, 2, "0.") == 0) {
        number.erase(start, 1);
    }
    return number;
}

int DigitsIn(const std::string& number) {
    const auto point = number.find('.');
    return point == std::string::npos ? 0 : static_cast<int>(number.size() - point - 1);
}

/// How many digits a tolerance needs. Rounding ±0.005 to ±0.01 would allow twice as much. A value that somebody
/// typed is shown in full. One that comes from the other unit has no end, so it may be off a little.
int DigitsFor(double tolerance, int least) {
    constexpr double kMayBeOff = 0.02;
    const int from = std::clamp(least, 0, kMostDigits);
    for (int digits = from; digits <= kMostDigits; ++digits) {
        const double power = std::pow(10.0, digits);
        if (std::abs(std::round(tolerance * power) / power - tolerance) <= 1.0e-9) {
            return digits;
        }
    }
    int digits = from;
    for (double power = std::pow(10.0, digits); digits < kMostDigits; ++digits, power *= 10.0) {
        if (std::abs(std::round(tolerance * power) / power - tolerance) <= kMayBeOff * std::abs(tolerance)) {
            break;
        }
    }
    return digits;
}

/// The numbers of one dimension, in the unit that they are written in.
struct Numbers {
    double value = 0.0;
    double upper = 0.0;
    double lower = 0.0;
    int digits = 2;
};

std::string Signed(const std::string& number, double value) {
    return value > 0.0 ? "+" + number : number;
}

/// ISO: a point, a leading zero, and no needless zeros at the end.
DimensionTexts IsoTexts(const Dimension& d, const Numbers& n, ToleranceKind tolerance) {
    const int digits = tolerance == ToleranceKind::None ? n.digits : std::max(DigitsFor(n.upper, n.digits), tolerance == ToleranceKind::Symmetric ? 0 : DigitsFor(n.lower, n.digits));
    const auto number = [&](double v) { return NumberText(v, digits); };
    const std::string size = d.prefix + NumberText(n.value, n.digits) + d.suffix;
    switch (tolerance) {
    case ToleranceKind::Symmetric:
        return {size + " " + kPlusMinus + number(n.upper), {}, {}, {}};
    case ToleranceKind::Deviation:
        return {size + " ", Signed(number(n.upper), n.upper), Signed(number(n.lower), n.lower), {}};
    case ToleranceKind::Limits:
        return {d.prefix, number(n.value + n.upper) + d.suffix, number(n.value + n.lower) + d.suffix, {}};
    case ToleranceKind::None:
        break;
    }
    return {size, {}, {}, {}};
}

/// ASME Y14.5. Inches have no leading zero, and a size has as many digits as its tolerance. Metric
/// sizes have a leading zero and no zeros at the end, but the two values of a tolerance have the
/// same number of digits. An angle has as many digits as its tolerance in both.
DimensionTexts AsmeTexts(const Dimension& d, const Numbers& n, ToleranceKind tolerance) {
    const bool isAngle = d.kind == DimensionKind::Angle;
    const bool isInch = !isAngle && d.unit > 1.0;
    const std::string degree = isAngle && d.suffix.starts_with(kDegree) ? kDegree : "";
    const std::string suffix = d.suffix.substr(degree.size());

    int digits = n.digits;
    if (tolerance != ToleranceKind::None) {
        digits = DigitsFor(n.upper, digits);
        if (tolerance != ToleranceKind::Symmetric) {
            digits = std::max(digits, DigitsFor(n.lower, digits));
        }
    }
    const auto needed = [&](std::initializer_list<double> values) {
        int most = 0;
        for (const double v : values) {
            most = std::max(most, DigitsIn(NumberText(v, digits)));
        }
        return most;
    };
    const auto written = [&](double v, int count) { return isInch ? WithoutLeadingZero(Fixed(v, digits)) : Fixed(v, count); };
    const auto size = [&](int count) { return d.prefix + written(n.value, count) + degree + suffix; };

    switch (tolerance) {
    case ToleranceKind::Symmetric: {
        const int count = isAngle ? needed({n.value, n.upper}) : needed({n.upper});
        return {size(isAngle ? count : needed({n.value})) + " " + kPlusMinus + written(n.upper, count) + degree, {}, {}, {}};
    }
    case ToleranceKind::Deviation: {
        const int count = isAngle ? needed({n.value, n.upper, n.lower}) : needed({n.upper, n.lower});
        // Zero stands alone in metric. In inches it has all digits, and the sign that the other value does not have.
        const auto offset = [&](double v, double other) {
            if (std::abs(v) > 1.0e-9) {
                return Signed(written(v, count), v) + degree;
            }
            return isInch ? (other > 0.0 ? "-" : "+") + written(0.0, count) : "0" + degree;
        };
        return {size(isAngle ? count : needed({n.value})) + " ", offset(n.upper, n.lower), offset(n.lower, n.upper), {}};
    }
    case ToleranceKind::Limits: {
        const double high = n.value + n.upper;
        const double low = n.value + n.lower;
        const int count = needed({high, low});
        if (!d.fit.empty()) { // The limits follow from the fit, so they are for information.
            return {size(needed({n.value})) + " (", written(high, count), written(low, count), ")"};
        }
        return {d.prefix, written(high, count) + degree + suffix, written(low, count) + degree + suffix, {}};
    }
    case ToleranceKind::None:
        break;
    }
    return {size(needed({n.value})), {}, {}, {}};
}

} // namespace

std::string NumberText(double value, int decimals) {
    std::string out = Fixed(value, decimals);
    if (out.find('.') != std::string::npos) {
        out.erase(out.find_last_not_of('0') + 1);
        if (out.back() == '.') {
            out.pop_back();
        }
    }
    return out;
}

std::string LengthNumber(double mm, double unit, int decimals, DimensionStandard standard) {
    const bool isInch = unit > 1.0;
    const int digits = decimals + (isInch ? 1 : 0);
    return isInch && standard == DimensionStandard::Asme ? WithoutLeadingZero(Fixed(mm / unit, digits)) : NumberText(mm / unit, digits);
}

namespace {

/// "4x " becomes "4X ".
std::string WithCapitalCount(std::string text) {
    const auto end = text.find_first_not_of("0123456789");
    if (end != std::string::npos && end > 0 && text[end] == 'x') {
        text[end] = 'X';
    }
    return text;
}

bool IsLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/// A word before or behind the number does not run into it. Signs and units such as R, SR and mm stay close.
constexpr std::size_t kShortestWord = 3;

std::string WithGapAfter(std::string text) {
    const auto first = std::find_if_not(text.rbegin(), text.rend(), IsLetter);
    return static_cast<std::size_t>(first - text.rbegin()) >= kShortestWord ? text + " " : text;
}

std::string WithGapBefore(std::string text) {
    const auto end = std::find_if_not(text.begin(), text.end(), IsLetter);
    return static_cast<std::size_t>(end - text.begin()) >= kShortestWord ? " " + text : text;
}

} // namespace

DimensionTexts TextsOf(const Dimension& dimension, double value) {
    const bool isLength = dimension.kind != DimensionKind::Angle;
    const double unit = isLength ? dimension.unit : 1.0;
    Numbers numbers{value / unit, dimension.upper / unit, dimension.lower / unit, dimension.decimals + (unit > 1.0 ? 1 : 0)};
    // Exact and reference sizes have no tolerance.
    auto tolerance = dimension.basic || dimension.reference ? ToleranceKind::None : dimension.tolerance;
    Dimension shown = dimension;
    shown.prefix = WithGapAfter(shown.prefix);
    shown.suffix = WithGapBefore(shown.suffix);
    const bool isAsme = dimension.standard == DimensionStandard::Asme;
    if (isAsme) {
        shown.prefix = WithCapitalCount(shown.prefix);
    }
    if (!dimension.fit.empty()) {
        const std::string degree = !isLength && shown.suffix.starts_with(kDegree) ? kDegree : "";
        shown.suffix = degree + " " + dimension.fit + shown.suffix.substr(degree.size());
        if (isAsme && tolerance == ToleranceKind::Deviation) {
            tolerance = ToleranceKind::Limits;
        }
    }
    auto out = isAsme ? AsmeTexts(shown, numbers, tolerance) : IsoTexts(shown, numbers, tolerance);
    if (dimension.reference) {
        out.before = "(" + out.before;
        out.after += ")";
    }
    if (isLength && dimension.look.hasOtherUnit) {
        out.after += " [" + LengthNumber(value, dimension.unit > 1.0 ? 1.0 : kInch, dimension.decimals, dimension.standard) + "]";
    }
    return out;
}

std::string DimensionText(const Dimension& dimension, double value) {
    const auto texts = TextsOf(dimension, value);
    if (texts.upper.empty()) {
        return texts.before + texts.after;
    }
    const bool isLimits = dimension.tolerance == ToleranceKind::Limits || !dimension.fit.empty();
    if (dimension.standard == DimensionStandard::Asme && isLimits) { // On one line the smaller limit comes first.
        return texts.before + texts.lower + "-" + texts.upper + texts.after;
    }
    return texts.before + texts.upper + "/" + texts.lower + texts.after;
}

std::string ToleranceNumber(const std::string& typed, double unit, DimensionStandard standard) {
    if (standard != DimensionStandard::Asme) {
        return typed;
    }
    constexpr const char* kNumber = "0123456789.";
    std::string out;
    for (std::size_t at = 0; at < typed.size();) {
        const auto from = std::min(typed.find_first_of(kNumber, at), typed.size());
        const auto end = std::min(typed.find_first_not_of(kNumber, from), typed.size());
        std::string number = typed.substr(from, end - from);
        out += typed.substr(at, from - at);
        at = end;
        if (std::count(number.begin(), number.end(), '.') != 1 || number.size() < 2) {
            out += number;
            continue;
        }
        if (unit > 1.0) {
            out += WithoutLeadingZero(std::move(number));
            continue;
        }
        if (number.front() == '.') {
            number.insert(0, "0");
        }
        number.erase(number.find_last_not_of('0') + 1);
        if (number.back() == '.') {
            number.pop_back();
        }
        out += number;
    }
    return out;
}

} // namespace spark3d::drawing
