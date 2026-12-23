#pragma once

#include "display_memory.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// A display that a program writes to.
class Display {
public:
    explicit Display(const nlohmann::json& j)
        : reference_(j.at("reference").get<std::string>()), supply_(j.at("supply").get<std::string>()), ground_(j.at("ground").get<std::string>()),
          address_(j.at("address").get<int>()) {
        const int rows = j.at("rows").get<int>();
        if (j.at("isText").get<bool>()) {
            text_.emplace(j.at("columns").get<int>(), rows);
        } else {
            pixels_.emplace(rows, j.at("isSh1106").get<bool>());
        }
        for (const auto& pin : j.at("pins")) {
            const auto port = pin.at("port").get<std::string>();
            pins_.push_back({port.empty() ? '\0' : port[0], pin.at("bit").get<int>()});
        }
        frames_.push_back({0.0, Content()});
    }

    /// The address on the I2C bus, or -1 when its signals come over single wires.
    [[nodiscard]] int Address() const { return address_; }
    [[nodiscard]] char EnablePort() const { return pins_[kEnable].port; }
    [[nodiscard]] int EnableBit() const { return pins_[kEnable].bit; }

    /// The level of the pin E. `isPinHigh` tells whether a pin of the microcontroller, a port and a bit, is high.
    void EnableChanged(int level, const auto& isPinHigh) {
        const bool falls = wasEnabled_ && level == 0;
        wasEnabled_ = level != 0;
        if (falls) {
            EnableFalls(isPinHigh);
        }
    }

    void EnableFalls(const auto& isPinHigh) {
        const auto isHigh = [&](std::size_t pin) { return pins_[pin].port != '\0' && isPinHigh(pins_[pin].port, pins_[pin].bit); };
        if (!isOn_ || isHigh(kReadWrite)) {
            return;
        }
        unsigned data = 0;
        for (std::size_t bit = 0; bit < 8; ++bit) {
            data |= isHigh(kData + bit) ? 1U << bit : 0U;
        }
        text_->Strobe(isHigh(kSelect), static_cast<std::uint8_t>(data));
        isChanged_ = true;
    }

    /// Whether it answers to this address.
    [[nodiscard]] bool Hears(int address) const { return address == address_ && isOn_; }

    void Start(int address) {
        if (address == address_ && pixels_) {
            pixels_->Start();
        }
    }

    void Byte(int address, int byte) {
        if (address != address_ || !isOn_) {
            return;
        }
        if (pixels_) {
            pixels_->Write(static_cast<std::uint8_t>(byte));
        } else {
            onI2c_.Write(*text_, static_cast<std::uint8_t>(byte));
        }
        isChanged_ = true;
    }

    void FindNodes(const std::vector<std::string>& names) {
        const auto place = [&names](const std::string& node) { return static_cast<std::size_t>(std::ranges::find(names, node) - names.begin()); };
        supplyPlace_ = place(supply_);
        groundPlace_ = place(ground_);
    }

    /// Before the program runs on, because it sends its first commands soon after switching on.
    void Supply(const std::vector<double>& values) {
        const auto at = [&](std::size_t place) { return place < values.size() ? values[place] : 0.0; };
        const double volts = at(supplyPlace_) - at(groundPlace_);
        const bool isOn = volts > (isOn_ ? 2.2 : 2.5);
        if (isOn != isOn_) {
            isOn_ = isOn;
            wasEnabled_ = false;
            onI2c_.Reset();
            text_ ? text_->Reset() : pixels_->Reset();
            isChanged_ = true;
        }
    }

    /// Keeps what it shows once the program has written all of it.
    void Look(double time) {
        if (isChanged_) {
            isChanged_ = false;
            lastChange_ = time;
            if (!isOpen_) {
                isOpen_ = true;
                firstChange_ = time;
            }
        } else if (isOpen_ && (time - lastChange_ > 0.005 || time - firstChange_ > 0.05)) {
            Keep(lastChange_);
        }
    }

    [[nodiscard]] nlohmann::json Result() {
        if (isOpen_ || isChanged_) {
            Keep(lastChange_);
        }
        nlohmann::json out{{"reference", reference_}, {"frames", nlohmann::json::array()}};
        for (const auto& [seconds, content] : frames_) {
            out["frames"].push_back({{"seconds", seconds}, {"content", content}});
        }
        return out;
    }

private:
    static constexpr std::size_t kSelect = 0;
    static constexpr std::size_t kReadWrite = 1;
    static constexpr std::size_t kEnable = 2;
    static constexpr std::size_t kData = 3;
    static constexpr std::size_t kMostFrames = 1000;

    struct Pin {
        char port;
        int bit;
    };
    struct Frame {
        double seconds;
        std::string content;
    };

    [[nodiscard]] std::string Content() const { return text_ ? text_->Content() : pixels_->Content(); }

    void Keep(double time) {
        isOpen_ = false;
        auto content = Content();
        if (content == frames_.back().content) {
            return;
        }
        if (frames_.size() < kMostFrames) {
            frames_.push_back({time, std::move(content)});
        } else {
            frames_.back() = {time, std::move(content)}; // At least the last picture is right.
        }
    }

    std::string reference_;
    std::string supply_;
    std::string ground_;
    int address_;
    std::vector<Pin> pins_;
    std::optional<TextMemory> text_;
    std::optional<PixelMemory> pixels_;
    TextOnI2c onI2c_;
    std::size_t supplyPlace_ = 0;
    std::size_t groundPlace_ = 0;
    bool isOn_ = false;
    bool wasEnabled_ = false;
    bool isChanged_ = false;
    bool isOpen_ = false; // It has changed since the last frame.
    double firstChange_ = 0.0;
    double lastChange_ = 0.0;
    std::vector<Frame> frames_;
};
