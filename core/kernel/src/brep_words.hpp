#pragma once

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace spark3d::kernel {

/// Open CASCADE reads the words of a BREP text into places of fixed size. Its own words and numbers have
/// fewer than 30 characters.
inline bool HasOverlongWord(std::string_view brepText) {
    constexpr std::size_t kLongestWord = 90;
    std::size_t length = 0;
    return std::ranges::any_of(brepText, [&](char c) {
        const bool space = c == ' ' || (c >= '\t' && c <= '\r');
        length = space ? 0 : length + 1;
        return length > kLongestWord;
    });
}

} // namespace spark3d::kernel
