#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::electronics {

/// Writes a program in the Intel HEX format.
class IntelHex {
public:
    void Add(std::uint32_t address, std::string_view bytes) {
        for (std::size_t done = 0; done < bytes.size();) {
            const auto now = address + static_cast<std::uint32_t>(done);
            if (now >> 16 != high_ || text_.empty()) {
                high_ = now >> 16;
                const char upper[] = {static_cast<char>(high_ >> 8), static_cast<char>(high_ & 0xFF)};
                Record(0, 4, {upper, 2});
            }
            const std::size_t step = std::min<std::size_t>({16, bytes.size() - done, 0x10000 - (now & 0xFFFF)});
            Record(now & 0xFFFF, 0, bytes.substr(done, step));
            done += step;
        }
    }

    [[nodiscard]] bool IsEmpty() const { return text_.empty(); }

    /// The whole text. Nothing can be added afterwards.
    [[nodiscard]] std::string Finish() {
        Record(0, 1, {});
        return std::move(text_);
    }

private:
    void Record(unsigned address, unsigned type, std::string_view data) {
        constexpr std::string_view kDigits = "0123456789ABCDEF";
        unsigned sum = 0;
        const auto add = [&](unsigned byte) {
            text_ += kDigits[byte / 16];
            text_ += kDigits[byte % 16];
            sum += byte;
        };
        text_ += ':';
        add(static_cast<unsigned>(data.size()));
        add(address / 256);
        add(address % 256);
        add(type);
        for (const char c : data) {
            add(static_cast<unsigned char>(c));
        }
        add((256 - sum % 256) % 256);
        text_ += '\n';
    }

    std::string text_;
    std::uint32_t high_ = 0;
};

} // namespace spark3d::electronics
