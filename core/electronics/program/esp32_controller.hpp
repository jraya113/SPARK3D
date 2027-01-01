#pragma once

#include "chip_controller.hpp"
#include "esp32_library.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

/// A chip of the ESP32 family. esp32sim simulates it, in a library that this program loads.
class Esp32Controller : public ChipController {
public:
    explicit Esp32Controller(const nlohmann::json& j) : ChipController(j) {
        const auto& p = j.at("esp32");
        const auto path = [&p](const char* name) {
            const auto text = p.at(name).get<std::string>();
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        };
        interval_ = p.at("interval").get<double>();
        enable_ = j.at("enable").get<std::string>();
        bootPin_ = p.at("bootPin").get<int>();
        if (!library_.Load(path("library"))) {
            throw std::runtime_error("The part that runs programs of the ESP32 is missing. Install Spark Designer again");
        }
        const auto flash = Read(path("image"));
        const auto rom = Read(path("rom"));
        chip_ = {library_.create(p.at("number").get<std::uint32_t>(), flash.data(), flash.size(), rom.data(), rom.size()), library_.destroy};
        Check();
        sent_.assign(pins_.size(), kNothing);
        volts_.assign(pins_.size(), -1.0F);
    }

    void FindNodes(const std::vector<std::string>& names) override {
        ChipController::FindNodes(names);
        enablePlace_ = static_cast<std::size_t>(std::ranges::find(names, enable_) - names.begin());
    }

    void Advance(double from, double to, const std::vector<double>& values) override {
        const auto volts = Measure(values);
        if (volts.supply < (state_ == State::Off ? 2.6 : 2.4)) {
            state_ = State::Off;
            last_ = to;
            Release();
            return;
        }
        // Without a connection the enable input is where the board holds it, which is high.
        const double enable = enablePlace_ < values.size() ? values[enablePlace_] - Ground(values) : volts.supply;
        isEnabled_ = enable > volts.supply * (isEnabled_ ? 0.25 : 0.75);
        if (!isEnabled_ || state_ == State::Off) {
            // Held at the start. The pin that chooses what starts has a weak resistor to the supply.
            state_ = State::Held;
            last_ = to;
            Release();
            if (auto* boot = BootPin()) {
                boot->highConducts = kPull;
            }
            heldSince_ = from;
            return;
        }
        if (state_ == State::Held) {
            if (to - heldSince_ < kStartTime) {
                last_ = to;
                return;
            }
            const auto* boot = BootPin();
            state_ = boot && boot->volts < volts.supply * 0.5 ? State::Waiting : State::Running;
            last_ = from;
            if (state_ == State::Waiting) {
                notes_.push_back(Reference() + ": its program did not start, because GPIO" + std::to_string(bootPin_) +
                                 " was low when the chip was switched on. The chip then waits for a new program");
            } else if (hasRun_) {
                library_.restart(chip_.get());
                sent_.assign(pins_.size(), kNothing);
                volts_.assign(pins_.size(), -1.0F);
                Check();
            }
        }
        if (state_ != State::Running || to - last_ < interval_) {
            return;
        }
        for (std::size_t i = 0; i < pins_.size(); ++i) {
            Tell(i, volts.supply);
        }
        const bool goesOn = library_.run(chip_.get(), (to - last_) * 1e9) != 0;
        TakeSerial(to);
        if (!goesOn) {
            state_ = State::Stopped;
            notes_.push_back(Reference() + ": its program stopped, because " + library_.error(chip_.get()));
            Release();
            return;
        }
        last_ = to;
        hasRun_ = true;
        for (auto& pin : pins_) {
            Apply(pin, to);
        }
    }

    void Finish() override {
        TakeSerial(last_);
        if (HasMoreAtUsb()) {
            AddSerial("\n\nAt the USB port of the chip:\n");
            AddSerial(usb_);
        }
    }

private:
    enum class State { Off, Held, Waiting, Running, Stopped };
    static constexpr double kPull = 1.0 / 45000.0;
    static constexpr double kStartTime = 5e-5;
    static constexpr int kNothing = -2; // Not told yet

    static std::vector<std::uint8_t> Read(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        std::vector<std::uint8_t> out(std::istreambuf_iterator<char>(in), {});
        if (out.empty()) {
            throw std::runtime_error("A file for the simulation of the ESP32 is missing. Install Spark Designer again");
        }
        return out;
    }

    void Check() {
        if (const std::string error = library_.error(chip_.get()); !error.empty()) {
            throw std::runtime_error("The program of " + Reference() + " could not be started: " + error);
        }
    }

    Pin* BootPin() {
        const auto it = std::ranges::find(pins_, bootPin_, &Pin::bit);
        return it == pins_.end() ? nullptr : &*it;
    }

    /// Tells the chip what the circuit does to a pin.
    void Tell(std::size_t i, double supply) {
        const auto& pin = pins_[i];
        const auto number = static_cast<std::uint8_t>(pin.bit);
        // What the chip drives itself, it knows without delay.
        const bool isDriven = pin.highConducts > 2 * kPull || pin.lowConducts > 2 * kPull;
        // A pin whose voltage is in between keeps its level, as with the real ones.
        const int level = isDriven ? -1 : pin.volts > supply * (sent_[i] == 1 ? 0.4 : 0.6) ? 1 : 0;
        if (level != sent_[i]) {
            library_.setPin(chip_.get(), number, level);
            sent_[i] = level;
        }
        const auto measured = static_cast<float>(std::max(0.0, pin.volts));
        if (pin.channel >= 0 && std::abs(measured - volts_[i]) > 1e-4F) {
            library_.setAnalog(chip_.get(), number, measured);
            volts_[i] = measured;
        }
    }

    /// Lets a pin do to the circuit what the program wants.
    void Apply(Pin& pin, double now) const {
        const auto state = library_.pin(chip_.get(), static_cast<std::uint8_t>(pin.bit));
        double high = state.level; // Part of the strength that goes to the supply
        switch (state.drive) {
            case Esp32Library::PinState::Open:
                pin.highConducts = state.pullUp != 0 ? kPull : 0.0;
                pin.lowConducts = state.pullDown != 0 ? kPull : 0.0;
                return;
            case Esp32Library::PinState::Switched: {
                // The part of the time until the next exchange in which the pin is high. So the
                // average is right, also when it switches faster than the exchanges can follow.
                const auto highUntil = [&state](double turns) { return std::floor(turns) * state.level + std::min(turns - std::floor(turns), state.level); };
                const double turns = now * state.hertz;
                const double next = turns + std::max(state.hertz * interval_, 1e-9);
                high = std::clamp((highUntil(next) - highUntil(turns)) / (next - turns), 0.0, 1.0);
                break;
            }
            default: break;
        }
        pin.highConducts = kStrong * high;
        pin.lowConducts = kStrong * (1.0 - high);
    }

    void TakeSerial(double now) {
        constexpr std::size_t kMostText = 1 << 20;
        std::size_t size = 0;
        const auto* text = library_.serial(chip_.get(), 0, &size);
        AddSerial({reinterpret_cast<const char*>(text), size});
        lastText_ = size > 0 ? now : lastText_;
        text = library_.serial(chip_.get(), 1, &size);
        if (usb_.size() < kMostText) {
            usb_.append(reinterpret_cast<const char*>(text), size);
        }
    }

    /// Programs write to the serial port, to the USB port or to both. Says whether the USB port got
    /// a line that the serial port did not get.
    [[nodiscard]] bool HasMoreAtUsb() const {
        const auto lines = [](std::string_view text) {
            std::vector<std::string_view> out;
            for (auto end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
                auto line = text.substr(0, end);
                while (!line.empty() && line.back() == '\r') {
                    line.remove_suffix(1);
                }
                if (!line.empty()) {
                    out.push_back(line);
                }
                text.remove_prefix(end + 1);
            }
            return out;
        };
        const auto atPort = lines(Serial());
        const std::set<std::string_view> known(atPort.begin(), atPort.end());
        auto atUsb = lines(usb_);
        // The serial port is slower, so its last lines can still be on their way.
        constexpr std::size_t kWaiting = 300;
        for (std::size_t waiting = 0; last_ - lastText_ < 0.01 && !atUsb.empty() && !known.contains(atUsb.back()) && waiting < kWaiting;) {
            waiting += atUsb.back().size();
            atUsb.pop_back();
        }
        return std::ranges::any_of(atUsb, [&known](std::string_view line) { return !known.contains(line); });
    }

    Esp32Library library_;
    std::unique_ptr<Esp32Library::Chip, void (*)(Esp32Library::Chip*)> chip_{nullptr, nullptr};
    std::string enable_;
    std::size_t enablePlace_ = 0;
    int bootPin_ = 0;
    double interval_ = 0.0;
    State state_ = State::Off;
    bool isEnabled_ = false;
    bool hasRun_ = false;
    double heldSince_ = 0.0;
    double last_ = 0.0;
    double lastText_ = 0.0;
    std::string usb_;
    std::vector<int> sent_;
    std::vector<float> volts_;
};
