#include "inflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace spark3d::rocketry {

namespace {

constexpr int kLongestCode = 15;

/// Hands out the bits of the data. After its end it gives zeros and remembers that.
class Bits {
public:
    explicit Bits(std::string_view data) : data_(data) {}

    unsigned Take(int count) {
        unsigned value = 0;
        for (int i = 0; i < count; ++i) {
            value |= One() << i;
        }
        return value;
    }

    unsigned One() {
        if (at_ / 8 >= data_.size()) {
            ended_ = true;
            return 0;
        }
        const auto byte = static_cast<unsigned char>(data_[at_ / 8]);
        const unsigned bit = (static_cast<unsigned>(byte) >> (at_ % 8)) & 1U;
        ++at_;
        return bit;
    }

    /// Whole bytes, from the next byte on.
    std::optional<std::string_view> Bytes(std::size_t count) {
        at_ = (at_ + 7) / 8 * 8;
        if (count > data_.size() - std::min(data_.size(), at_ / 8)) {
            return std::nullopt;
        }
        const auto bytes = data_.substr(at_ / 8, count);
        at_ += 8 * count;
        return bytes;
    }

    [[nodiscard]] bool Ended() const { return ended_; }

private:
    std::string_view data_;
    std::size_t at_ = 0;
    bool ended_ = false;
};

/// A Huffman code, given by how many bits each symbol has.
class Code {
public:
    explicit Code(std::span<const std::uint8_t> lengths) {
        for (const auto length : lengths) {
            ++count_[length];
        }
        count_[0] = 0;
        std::array<int, kLongestCode + 2> start{};
        for (std::size_t length = 1; length <= kLongestCode; ++length) {
            start[length + 1] = start[length] + count_[length];
        }
        symbols_.fill(0);
        for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
            if (lengths[symbol] != 0) {
                symbols_[static_cast<std::size_t>(start[lengths[symbol]]++)] = static_cast<std::uint16_t>(symbol);
            }
        }
    }

    /// The next symbol, or -1 when the bits are none.
    [[nodiscard]] int Next(Bits& bits) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (std::size_t length = 1; length <= kLongestCode; ++length) {
            code |= static_cast<int>(bits.One());
            const int count = count_[length];
            if (code - first < count) {
                return symbols_[static_cast<std::size_t>(index + code - first)];
            }
            index += count;
            first = (first + count) * 2;
            code *= 2;
        }
        return -1;
    }

private:
    std::array<int, kLongestCode + 1> count_{};
    std::array<std::uint16_t, 288> symbols_{};
};

struct Codes {
    Code letters;
    Code distances;
};

Codes FixedCodes() {
    std::array<std::uint8_t, 288> letters{};
    std::fill(letters.begin(), letters.begin() + 144, std::uint8_t{8});
    std::fill(letters.begin() + 144, letters.begin() + 256, std::uint8_t{9});
    std::fill(letters.begin() + 256, letters.begin() + 280, std::uint8_t{7});
    std::fill(letters.begin() + 280, letters.end(), std::uint8_t{8});
    std::array<std::uint8_t, 30> distances{};
    distances.fill(5);
    return {Code(letters), Code(distances)};
}

std::optional<Codes> ReadCodes(Bits& bits) {
    constexpr std::array<std::size_t, 19> kOrder{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const std::size_t letters = 257 + bits.Take(5);
    const std::size_t distances = 1 + bits.Take(5);
    const std::size_t given = 4 + bits.Take(4);
    if (letters > 286 || distances > 30) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 19> lengthLengths{};
    for (std::size_t i = 0; i < given; ++i) {
        lengthLengths[kOrder[i]] = static_cast<std::uint8_t>(bits.Take(3));
    }
    const Code lengthCode(lengthLengths);
    std::array<std::uint8_t, 286 + 30> lengths{};
    for (std::size_t i = 0; i < letters + distances;) {
        const int symbol = lengthCode.Next(bits);
        if (symbol < 0 || bits.Ended() || (symbol == 16 && i == 0)) {
            return std::nullopt;
        }
        if (symbol < 16) {
            lengths[i++] = static_cast<std::uint8_t>(symbol);
            continue;
        }
        const std::uint8_t value = symbol == 16 ? lengths[i - 1] : std::uint8_t{0};
        const std::size_t repeat = symbol == 16 ? 3 + bits.Take(2) : symbol == 17 ? 3 + bits.Take(3) : 11 + bits.Take(7);
        if (i + repeat > letters + distances) {
            return std::nullopt;
        }
        std::fill_n(lengths.begin() + static_cast<std::ptrdiff_t>(i), repeat, value);
        i += repeat;
    }
    const std::span<const std::uint8_t> all(lengths);
    return Codes{Code(all.first(letters)), Code(all.subspan(letters, distances))};
}

bool UnpackBlock(Bits& bits, const Codes& codes, std::string& out, std::size_t most) {
    constexpr std::array<int, 29> kLength{3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                          31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    constexpr std::array<int, 29> kLengthBits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    constexpr std::array<int, 30> kDistance{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                            193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    while (true) {
        const int symbol = codes.letters.Next(bits);
        if (symbol < 0 || bits.Ended()) {
            return false;
        }
        if (symbol == 256) {
            return true;
        }
        if (symbol < 256) {
            if (out.size() >= most) {
                return false;
            }
            out += static_cast<char>(static_cast<unsigned char>(symbol));
            continue;
        }
        const auto kind = static_cast<std::size_t>(symbol - 257);
        if (kind >= kLength.size()) {
            return false;
        }
        const std::size_t length = static_cast<std::size_t>(kLength[kind]) + bits.Take(kLengthBits[kind]);
        const int far = codes.distances.Next(bits);
        if (far < 0 || far >= static_cast<int>(kDistance.size())) {
            return false;
        }
        const int extra = far < 2 ? 0 : far / 2 - 1;
        const std::size_t distance = static_cast<std::size_t>(kDistance[static_cast<std::size_t>(far)]) + bits.Take(extra);
        if (bits.Ended() || distance > out.size() || length > most - std::min(most, out.size())) {
            return false;
        }
        for (std::size_t i = 0; i < length; ++i) {
            out += out[out.size() - distance]; // May repeat what it has just written
        }
    }
}

} // namespace

std::optional<std::string> Inflate(std::string_view packed, std::size_t most) {
    Bits bits(packed);
    std::string out;
    bool last = false;
    while (!last) {
        last = bits.One() == 1;
        const unsigned kind = bits.Take(2);
        if (bits.Ended() || kind == 3) {
            return std::nullopt;
        }
        if (kind == 0) {
            const auto header = bits.Bytes(4);
            if (!header) {
                return std::nullopt;
            }
            const auto byte = [&header](std::size_t i) { return static_cast<std::size_t>(static_cast<unsigned char>((*header)[i])); };
            const std::size_t length = byte(0) | (byte(1) << 8);
            const auto bytes = bits.Bytes(length);
            if ((length ^ 0xFFFF) != (byte(2) | (byte(3) << 8)) || !bytes || length > most - std::min(most, out.size())) {
                return std::nullopt;
            }
            out += *bytes;
            continue;
        }
        const auto codes = kind == 1 ? std::optional(FixedCodes()) : ReadCodes(bits);
        if (!codes || !UnpackBlock(bits, *codes, out, most)) {
            return std::nullopt;
        }
    }
    return out;
}

} // namespace spark3d::rocketry
