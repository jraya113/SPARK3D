#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

/// The first analog converter of an STM32F1, F4 or F7, as far as programs use it that wait for each
/// value. A conversion is ready at once. DMA, interrupts and injected channels are left out.
class Stm32Converter {
public:
    explicit Stm32Converter(bool isF1) : isF1_(isF1) {}

    /// As a part of the reference voltage.
    void SetInput(int channel, double part) {
        if (channel >= 0 && channel < kChannels) {
            inputs_[static_cast<std::size_t>(channel)] = std::clamp(part, 0.0, 1.0);
        }
    }

    [[nodiscard]] std::uint32_t Read(std::uint32_t offset) {
        if (offset == kStatus) {
            return (isReady_ ? kEndOfConversion : 0U) | (hasStarted_ ? kStarted : 0U);
        }
        if (offset == kData) {
            const auto value = Value(place_);
            isReady_ = false;
            Next();
            return value;
        }
        return offset / 4 < registers_.size() ? registers_[offset / 4] : 0U;
    }

    void Write(std::uint32_t offset, std::uint32_t value) {
        if (offset == kStatus) {
            isReady_ = isReady_ && (value & kEndOfConversion) != 0;
            hasStarted_ = hasStarted_ && (value & kStarted) != 0;
            return;
        }
        if (offset / 4 >= registers_.size() || offset == kData) {
            return;
        }
        const auto before = registers_[offset / 4];
        registers_[offset / 4] = value;
        if (offset != kControl2) {
            return;
        }
        const std::uint32_t start = isF1_ ? 1U << 22 : 1U << 30;
        // On an F1, switching on what is on already starts it too.
        const bool isRepeated = isF1_ && (before & 1U) != 0 && value == before;
        // These end by themselves: the start, and the two calibrations of an F1.
        registers_[offset / 4] &= ~(start | (isF1_ ? 0xCU : 0U));
        if ((value & 1U) != 0 && ((value & start) != 0 || isRepeated)) {
            place_ = 0;
            isReady_ = hasStarted_ = true;
        }
    }

private:
    static constexpr int kChannels = 19;
    static constexpr std::uint32_t kStatus = 0x00;
    static constexpr std::uint32_t kControl1 = 0x04;
    static constexpr std::uint32_t kControl2 = 0x08;
    static constexpr std::uint32_t kSequence1 = 0x2C;
    static constexpr std::uint32_t kSequence3 = 0x34;
    static constexpr std::uint32_t kData = 0x4C;
    static constexpr std::uint32_t kEndOfConversion = 1U << 1;
    static constexpr std::uint32_t kStarted = 1U << 4;

    [[nodiscard]] std::uint32_t Value(std::uint32_t place) const {
        // Six channels in each register, the first ones in the last register.
        const auto channel = (registers_[(kSequence3 - 4U * (place / 6U)) / 4U] >> (5U * (place % 6U))) & 0x1FU;
        const unsigned bits = isF1_ ? 12U : 12U - 2U * ((registers_[kControl1 / 4] >> 24) & 3U);
        const double most = static_cast<double>((1U << bits) - 1U);
        const auto value = channel < inputs_.size() ? static_cast<std::uint32_t>(std::lround(inputs_[channel] * most)) : 0U;
        const bool isLeft = (registers_[kControl2 / 4] & (1U << 11)) != 0;
        return isLeft ? value << (16U - bits) : value;
    }

    void Next() {
        const bool scans = (registers_[kControl1 / 4] & (1U << 8)) != 0;
        const bool repeats = (registers_[kControl2 / 4] & (1U << 1)) != 0;
        const std::uint32_t last = scans ? (registers_[kSequence1 / 4] >> 20) & 0xFU : 0U;
        if (hasStarted_ && place_ < last) {
            ++place_;
            isReady_ = true;
        } else if (hasStarted_ && repeats) {
            place_ = 0;
            isReady_ = true;
        }
    }

    bool isF1_;
    bool isReady_ = false;
    bool hasStarted_ = false;
    std::uint32_t place_ = 0; // In the sequence of channels
    std::array<double, kChannels> inputs_{};
    std::array<std::uint32_t, 0x400 / 4> registers_{};
};
