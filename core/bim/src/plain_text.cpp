#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <locale>
#include <sstream>

namespace spark3d::bim {

namespace {

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

/// 10^0 to 10^22 are exact as double.
constexpr std::array<double, 23> kTens{1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                       1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
constexpr int kExactDigits = 15;

} // namespace

const char* ReadNumber(const char* from, const char* end, double& value) {
    const char* at = from;
    const bool isNegative = at < end && *at == '-';
    at += isNegative ? 1 : 0;
    std::uint64_t digits = 0;
    int count = 0; // Without zeros at the start
    int power = 0;
    bool hasDigit = false;
    bool isAfterPoint = false;
    for (; at < end && (IsDigit(*at) || (*at == '.' && !isAfterPoint)); ++at) {
        if (*at == '.') {
            isAfterPoint = true;
            continue;
        }
        hasDigit = true;
        power -= isAfterPoint ? 1 : 0;
        if (digits != 0 || *at != '0') {
            ++count;
            digits = count <= kExactDigits ? digits * 10 + static_cast<std::uint64_t>(*at - '0') : digits;
        }
    }
    if (!hasDigit) {
        return nullptr;
    }
    if (at < end && (*at == 'e' || *at == 'E')) {
        const char* digit = at + 1;
        const bool isSmall = digit < end && *digit == '-';
        digit += digit < end && (*digit == '-' || *digit == '+') ? 1 : 0;
        if (digit < end && IsDigit(*digit)) {
            int exponent = 0;
            for (; digit < end && IsDigit(*digit); ++digit) {
                exponent = std::min(exponent * 10 + (*digit - '0'), 9999);
            }
            power += isSmall ? -exponent : exponent;
            at = digit;
        }
    }
    if (count <= kExactDigits && std::abs(power) < static_cast<int>(kTens.size())) {
        const double whole = static_cast<double>(digits);
        const double ten = kTens[static_cast<std::size_t>(std::abs(power))];
        value = power < 0 ? whole / ten : whole * ten; // Both are exact, so this rounds only once.
        value = isNegative ? -value : value;
        return at;
    }
    std::istringstream in(std::string(from, at));
    in.imbue(std::locale::classic());
    double read = 0.0;
    in >> read;
    if (in.fail() && read == 0.0) {
        return nullptr;
    }
    value = read; // The largest number when the text says more
    return at;
}

double NumberOr(std::string_view text, double otherwise) {
    double value = 0.0;
    return ReadNumber(text.data(), text.data() + text.size(), value) ? value : otherwise;
}

std::string NumberText(double value) {
    std::array<char, 32> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return error == std::errc{} ? std::string(buffer.data(), end) : std::string("0");
}

std::string PathText(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

} // namespace spark3d::bim
