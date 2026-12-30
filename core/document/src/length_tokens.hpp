#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// The parts of a length as it was typed..
namespace spark3d::document::length {

struct Token {
    enum class Kind { Number,
                      Unit,
                      Name,     // A parameter
                      Function, // Or a constant
                      Other };
    Kind kind = Kind::Other;
    std::string text;
    const char* factor = nullptr; // Of a unit
};

[[nodiscard]] std::vector<Token> Split(std::string_view text);
/// "1 1/2" as (1+1/2)
void JoinMixedNumbers(std::vector<Token>& tokens);
/// The first `count` tokens as one text again.
[[nodiscard]] std::string Joined(const std::vector<Token>& tokens, std::size_t count);

} // namespace spark3d::document::length
