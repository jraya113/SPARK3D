#pragma once

#include <charconv>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

/// Exception-free, locale-independent parsing for untrusted text files (private to core/io).
namespace spark3d::io::detail {

inline constexpr std::string_view kWhitespace = " \t\r\n\f\v";

[[nodiscard]] inline std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kWhitespace) - first + 1);
}

[[nodiscard]] inline std::vector<std::string_view> SplitFields(
    std::string_view text,
    std::string_view separators = kWhitespace) {
    std::vector<std::string_view> fields;
    for (auto start = text.find_first_not_of(separators); start != std::string_view::npos;) {
        const auto end = text.find_first_of(separators, start);
        fields.push_back(text.substr(start, end == std::string_view::npos ? end : end - start));
        start = end == std::string_view::npos ? end : text.find_first_not_of(separators, end);
    }
    return fields;
}

/// Parses all of `text` as an integer. Fails on other characters and on overflow.
template <typename Int>
[[nodiscard]] std::optional<Int> ParseInt(std::string_view text) {
    Int value{};
    const char* const end = text.data() + text.size();
    const auto res = std::from_chars(text.data(), end, value);
    if (res.ec != std::errc{} || res.ptr != end) {
        return std::nullopt;
    }
    return value;
}

/// Parses all of `text` as a finite number. A leading '+' is accepted, as in most CAD files.
[[nodiscard]] inline std::optional<double> ParseDouble(std::string_view text) {
    if (text.size() > 1 && text[0] == '+' && text[1] != '-') {
        text.remove_prefix(1);
    }
    double value = 0.0;
    const char* const end = text.data() + text.size();
    const auto res = std::from_chars(text.data(), end, value);
    if (res.ec != std::errc{} || res.ptr != end || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] inline std::optional<float> ParseFloat(std::string_view text) {
    const auto value = ParseDouble(text);
    if (!value || std::abs(*value) > static_cast<double>(std::numeric_limits<float>::max())) {
        return std::nullopt;
    }
    return static_cast<float>(*value);
}

} // namespace spark3d::io::detail
