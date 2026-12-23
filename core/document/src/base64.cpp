#include "base64.hpp"

#include <array>
#include <cstdint>

namespace spark3d::document {

namespace {

constexpr std::string_view kLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

} // namespace

std::string EncodeBase64(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const auto byte = [&](std::size_t k) {
            return i + k < bytes.size() ? static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i + k])) : 0U;
        };
        const std::uint32_t group = byte(0) << 16U | byte(1) << 8U | byte(2);
        for (std::size_t k = 0; k < 4; ++k) {
            out += i + k > bytes.size() ? '=' : kLetters[(group >> (18U - 6U * k)) & 63U];
        }
    }
    return out;
}

std::optional<std::string> DecodeBase64(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    static const std::array<int, 256> kValues = [] {
        std::array<int, 256> values{};
        values.fill(-1);
        for (std::size_t i = 0; i < kLetters.size(); ++i) {
            values[static_cast<unsigned char>(kLetters[i])] = static_cast<int>(i);
        }
        return values;
    }();
    const std::size_t padding = text.ends_with("==") ? 2 : text.ends_with("=") ? 1 : 0;
    std::string out;
    out.reserve(text.size() / 4 * 3);
    std::uint32_t group = 0;
    for (std::size_t i = 0; i < text.size() - padding; ++i) {
        const int value = kValues[static_cast<unsigned char>(text[i])];
        if (value < 0) {
            return std::nullopt;
        }
        group = group << 6U | static_cast<std::uint32_t>(value);
        if (i % 4 == 3) {
            out += {static_cast<char>(group >> 16U & 255U), static_cast<char>(group >> 8U & 255U), static_cast<char>(group & 255U)};
            group = 0;
        }
    }
    if (padding == 1) {
        out += {static_cast<char>(group >> 10U & 255U), static_cast<char>(group >> 2U & 255U)};
    } else if (padding == 2) {
        out += static_cast<char>(group >> 4U & 255U);
    }
    return out;
}

} // namespace spark3d::document
