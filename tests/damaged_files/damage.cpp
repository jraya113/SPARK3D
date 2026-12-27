#include "damage.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <random>
#include <string_view>

namespace spark3d::tests {

namespace {

/// The distributions of the standard library give other numbers on other computers, so this has its own.
class Dice {
public:
    explicit Dice(std::uint64_t number) : engine_(number) {}
    /// From 0 to `count` - 1
    std::size_t Below(std::size_t count) { return count == 0 ? 0 : static_cast<std::size_t>(engine_() % count); }

private:
    std::mt19937_64 engine_;
};

bool IsNumberPart(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '-' || c == '+';
}

void ReplaceNumber(std::string& bytes, Dice& dice) {
    static constexpr std::array<std::string_view, 16> kNumbers{
        "0", "-1", "1", "2147483647", "2147483648", "-2147483649", "4294967296", "9223372036854775808", "99999999999999999999999",
        "1e308", "-1e308", "1e-320", "1e999", "nan", "0.0000001", ""};
    const std::size_t from = dice.Below(bytes.size());
    const auto start = std::find_if(bytes.begin() + static_cast<std::ptrdiff_t>(from), bytes.end(), IsNumberPart);
    const auto end = std::find_if_not(start, bytes.end(), IsNumberPart);
    bytes.replace(start, end, kNumbers[dice.Below(kNumbers.size())]);
}

/// Sizes, counts and offsets of binary files are often four bytes long.
void ReplaceBinaryNumber(std::string& bytes, Dice& dice) {
    static constexpr std::array<std::uint32_t, 8> kNumbers{0U, 1U, 0x7FU, 0xFFFFU, 0x7FFFFFFFU, 0x80000000U, 0xFFFFFFFFU, 0x7FC00000U};
    const std::uint32_t number = kNumbers[dice.Below(kNumbers.size())];
    const std::size_t at = dice.Below(bytes.size());
    for (std::size_t i = 0; i < 4 && at + i < bytes.size(); ++i) {
        bytes[at + i] = static_cast<char>(number >> (8U * i) & 0xFFU);
    }
}

void DamageOnce(std::string& bytes, Dice& dice) {
    const std::size_t at = dice.Below(bytes.size() + 1);
    const std::size_t length = dice.Below(std::min<std::size_t>(bytes.size(), 64)) + 1;
    switch (bytes.empty() ? 1 : dice.Below(9)) {
    case 0: // One bit
        bytes[dice.Below(bytes.size())] ^= static_cast<char>(1U << dice.Below(8));
        break;
    case 1:
        bytes.insert(at, 1, static_cast<char>(dice.Below(256)));
        break;
    case 2: // A piece is missing
        bytes.erase(at, length);
        break;
    case 3: // A piece is there twice, perhaps at another place
        bytes.insert(dice.Below(bytes.size() + 1), bytes.substr(at, length));
        break;
    case 4: // The end is missing
        bytes.resize(at);
        break;
    case 5: // A piece has become empty
        std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(at), std::min(length, bytes.size() - at), '\0');
        break;
    case 6:
        ReplaceBinaryNumber(bytes, dice);
        break;
    default:
        ReplaceNumber(bytes, dice);
        break;
    }
}

} // namespace

std::string Damage(std::string bytes, std::uint64_t number) {
    Dice dice(number);
    const std::size_t places = 1 + dice.Below(4);
    for (std::size_t i = 0; i < places; ++i) {
        DamageOnce(bytes, dice);
    }
    return bytes;
}

} // namespace spark3d::tests
