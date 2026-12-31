#include "spark3d/services/updates/version.hpp"

#include <algorithm>
#include <charconv>

namespace spark3d::services::updates {

namespace {

constexpr std::size_t kLongestText = 100;
constexpr std::size_t kMostDigits = 15; // Fits into a number.

bool IsNumber(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

bool IsWord(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
    });
}

/// SemVer allows no zeros in front, which would give one version two names.
bool IsPlainNumber(std::string_view text) {
    return IsNumber(text) && text.size() <= kMostDigits && (text.size() == 1 || text.front() != '0');
}

std::vector<std::string_view> Pieces(std::string_view text) {
    std::vector<std::string_view> out;
    for (;;) {
        const auto dot = text.find('.');
        out.push_back(text.substr(0, dot));
        if (dot == std::string_view::npos) {
            return out;
        }
        text.remove_prefix(dot + 1);
    }
}

std::strong_ordering Compare(const std::string& a, const std::string& b) {
    const bool isNumber = IsNumber(a);
    if (isNumber != IsNumber(b)) {
        return isNumber ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (isNumber && a.size() != b.size()) {
        return a.size() <=> b.size();
    }
    return a.compare(b) <=> 0;
}

} // namespace

std::string Version::Text() const {
    std::string text = std::to_string(number[0]) + '.' + std::to_string(number[1]) + '.' + std::to_string(number[2]);
    for (std::size_t i = 0; i < review.size(); ++i) {
        text += (i == 0 ? '-' : '.') + review[i];
    }
    return text;
}

std::strong_ordering Version::operator<=>(const Version& other) const {
    if (const auto order = number <=> other.number; order != 0) {
        return order;
    }
    if (IsReview() != other.IsReview()) {
        return IsReview() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    for (std::size_t i = 0; i < std::min(review.size(), other.review.size()); ++i) {
        if (const auto order = Compare(review[i], other.review[i]); order != 0) {
            return order;
        }
    }
    return review.size() <=> other.review.size();
}

std::optional<Version> ReadVersion(std::string_view text) {
    if (text.size() > kLongestText) {
        return std::nullopt;
    }
    if (text.starts_with('v')) {
        text.remove_prefix(1);
    }
    Version version;
    const auto dash = text.find('-');
    const auto numbers = Pieces(text.substr(0, dash));
    if (numbers.size() != version.number.size() || !std::ranges::all_of(numbers, IsPlainNumber)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        std::from_chars(numbers[i].data(), numbers[i].data() + numbers[i].size(), version.number[i]);
    }
    if (dash != std::string_view::npos) {
        for (const auto piece : Pieces(text.substr(dash + 1))) {
            if (!IsWord(piece) || (IsNumber(piece) && !IsPlainNumber(piece))) {
                return std::nullopt;
            }
            version.review.emplace_back(piece);
        }
    }
    return version;
}

} // namespace spark3d::services::updates
