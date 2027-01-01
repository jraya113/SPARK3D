#include "spark3d/document/scan_solid.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>

// Writes and reads the spaces that were found in a scan.
namespace spark3d::document {

std::string TextOf(const kernel::KnownSpaces& spaces) {
    std::string text;
    for (const auto& [key, isPart] : spaces) {
        std::array<char, 16> digits{};
        const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), key, 16).ptr;
        text += (text.empty() ? "" : " ") + std::string(isPart ? "+" : "-") + std::string(digits.data(), end);
    }
    return text;
}

kernel::KnownSpaces KnownSpacesOf(std::string_view text) {
    kernel::KnownSpaces spaces;
    while (!text.empty()) {
        const auto word = text.substr(0, text.find(' '));
        text.remove_prefix(std::min(text.size(), word.size() + 1));
        std::uint64_t key = 0;
        if (word.size() > 1 && (word.front() == '+' || word.front() == '-') &&
            std::from_chars(word.data() + 1, word.data() + word.size(), key, 16).ptr == word.data() + word.size()) {
            spaces[key] = word.front() == '+';
        }
    }
    return spaces;
}

} // namespace spark3d::document
