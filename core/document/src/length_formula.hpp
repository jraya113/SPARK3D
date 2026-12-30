#pragma once

#include "length_tokens.hpp"
#include "spark3d/document/length_unit.hpp"

#include <cstddef>
#include <vector>

// Finds the plain numbers of a formula that are lengths: the 5 in "width + 5", but not the 2 in "width * 2".
namespace spark3d::document::length {

/// Tokens that together give a number without a unit where a length has to be.
struct BareLength {
    std::size_t first = 0;
    std::size_t last = 0;
    int power = 1; // 2 where an area has to be
};

struct Findings {
    bool isKnown = false; // The formula was understood, and its units fit together
    std::vector<BareLength> bare;
    std::vector<BareLength> withUnit; // Numbers with a unit behind them, which is the last token
};

/// `wanted` is what the formula has to give. The outer ones come before those inside them.
[[nodiscard]] Findings FindBareLengths(const std::vector<Token>& tokens, const KindOfName& kindOf, ValueKind wanted = ValueKind::Length);

} // namespace spark3d::document::length
