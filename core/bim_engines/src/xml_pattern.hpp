#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::bim_engines {

/// Letters by their numbers in Unicode, as ranges in order that don't touch
using LetterRanges = std::vector<std::pair<char32_t, char32_t>>;

/// A pattern by the rules of XML Schema, which always stands for the whole text. It follows all ways through the pattern
/// at once, so that the time grows only with the length of the pattern times that of the text.
class XmlPattern {
public:
    /// Nothing when it is no pattern, when it is too large, or when it asks for a class of Unicode such as \p{Lu}
    [[nodiscard]] static std::optional<XmlPattern> Read(std::string_view text);
    /// False for texts of more than 10,000 letters
    [[nodiscard]] bool Fits(std::string_view text) const;

private:
    friend class PatternReader;
    struct State {
        enum class Kind { Letter, Either, End } kind = Kind::End;
        int next = -1;
        int other = -1; // Of Either
        LetterRanges letters{};
    };
    std::vector<State> states_;
    int start_ = 0;
};

} // namespace spark3d::bim_engines
