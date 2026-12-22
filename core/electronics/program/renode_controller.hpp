#pragma once

#include "chip_controller.hpp"
#include "renode_link.hpp"
#include "stm32_converter.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

/// An ARM or RISC-V chip, which Renode simulates.
class RenodeController : public ChipController {
public:
    explicit RenodeController(const nlohmann::json& j) : ChipController(j) {
        const auto& r = j.at("renode");
        const auto path = [&r](const char* name) {
            const auto text = r.at(name).get<std::string>();
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        };
        folder_ = path("folder");
        kind_ = r.at("ports").get<std::string>();
        firstPort_ = r.at("firstPort").get<std::uint32_t>();
        portDistance_ = r.at("portDistance").get<std::uint32_t>();
        interval_ = r.at("interval").get<double>();
        serialPorts_ = r.at("serialPorts").get<int>();
        link_ = std::make_unique<RenodeLink>(path("program"), folder_ / "chip.resc");
        for (const auto& pin : pins_) {
            if (pin.bit >= 0 && !ports_.contains(pin.port)) {
                Port port;
                port.number = link_->Port(kind_ == "nrf52" ? std::string("gpio") + pin.port : kind_ == "sifive" ? "gpioInputs" : std::string("gpioPort") + pin.port);
                port.address = firstPort_ + portDistance_ * static_cast<std::uint32_t>(pin.port - (kind_ == "nrf52" || kind_ == "sifive" ? '0' : 'A'));
                ports_.emplace(pin.port, port);
            }
        }
        const auto converter = r.at("converter").get<std::string>();
        if (converter == "own") {
            own_.emplace(kind_ == "stm32f1");
            link_->AnswerFor("spark3dConverter", {[this](std::uint32_t address) { return own_->Read(address & 0x3FFU); },
                                                  [this](std::uint32_t address, std::uint32_t value) { own_->Write(address & 0x3FFU, value); }});
        } else if (!converter.empty()) {
            converter_ = link_->Converter(converter);
        }
        PrepareReset();
    }

    void Advance(double from, double to, const std::vector<double>& values) override {
        const auto volts = Measure(values);
        if (volts.supply < (isOn_ ? 1.7 : 1.8)) {
            isOn_ = false;
            last_ = to;
            Release();
            return;
        }
        if (!isOn_) {
            isOn_ = true;
            last_ = from;
            if (hasRun_) {
                link_->RunScript(folder_ / "restart.resc");
                PrepareReset();
                sentHigh_.clear();
                sentVolts_.clear();
                looseHigh_.clear();
            }
        }
        // An exchange with Renode takes much longer than a step of the circuit.
        if (to - last_ < interval_) {
            return;
        }
        const double reference = volts.reference > 0.5 ? volts.reference : volts.supply;
        for (const auto& pin : pins_) {
            if (pin.bit >= 0) {
                SendLevel(pin.port, pin.bit, pin.volts, volts.supply);
            }
            if (pin.channel >= 0) {
                SendVolts(pin.channel, pin.volts / reference);
            }
        }
        link_->RunFor(to - last_);
        last_ = to;
        hasRun_ = true;
        ReadPorts();
        PullUpLoosePins();
        for (auto& pin : pins_) {
            if (pin.bit >= 0) {
                const auto state = StateOf(ports_.at(pin.port), pin.bit);
                pin.highConducts = state == State::High ? kStrong : state == State::PulledUp ? kWeak : 0.0;
                pin.lowConducts = state == State::Low ? kStrong : state == State::PulledDown ? kWeak : 0.0;
            }
        }
    }

    void Finish() override {
        link_.reset(); // Then its files are complete.
        for (int i = 0; i < serialPorts_; ++i) {
            std::ifstream in(folder_ / ("serial" + std::to_string(i) + ".txt"), std::ios::binary);
            AddSerial(std::string(std::istreambuf_iterator<char>(in), {}));
        }
    }

private:
    static constexpr std::uint32_t kKept = 0xA0000000; // The memory "spark3dPorts" that the script of the chip fills

    enum class State { Open, High, Low, PulledUp, PulledDown };

    struct Port {
        int number = 0;
        std::uint32_t address = 0;
        std::vector<std::uint32_t> registers;
        std::vector<std::uint32_t> pulls; // More of them, which lie elsewhere
        std::uint32_t wasHigh = 0;        // Pins that a part of the chip, such as a timer, drives: at the last exchange
        std::uint32_t isDriven = 0;       // Those that have risen since
    };

    /// Renode ignores it when a program sets a pin to 0, which means input, and nothing has been
    /// written to its port before. So what the registers hold at the start is written to them.
    void PrepareReset() {
        if (kind_ == "stm32f1") {
            // In the same way, this connects the timers to their usual pins.
            constexpr std::uint32_t kPinFunctions = 0x40010004;
            link_->Write(kPinFunctions, 0);
        }
        for (const auto& [name, port] : ports_) {
            if (kind_ == "stm32") {
                for (const std::uint32_t offset : {0x00U, 0x0CU}) {
                    link_->Write(port.address + offset, link_->Read(port.address + offset, 1)[0]);
                }
            }
        }
    }

    /// A pin whose voltage is in between keeps its level, as with the real ones.
    void SendLevel(char port, int bit, double volts, double supply) {
        const auto& p = ports_.at(port);
        // A timer drives this pin. Renode would take the level for that of the timer.
        if (!p.registers.empty() && kind_ == "stm32" && ((p.registers[0] >> (2 * bit)) & 3U) == 2U) {
            sentHigh_.erase({port, bit});
            return;
        }
        const auto sent = sentHigh_.find({port, bit});
        const bool wasHigh = sent != sentHigh_.end() && sent->second;
        const bool isHigh = volts > supply * (wasHigh ? 0.4 : 0.6);
        // Most ports ignore what comes while the pin is an output, so they are told again afterwards.
        if (IsOutput(p, bit)) {
            sentHigh_.erase({port, bit});
        } else if (sent == sentHigh_.end() || wasHigh != isHigh) {
            SetPin(p, bit, isHigh);
            sentHigh_[{port, bit}] = isHigh;
        }
    }

    [[nodiscard]] bool IsOutput(const Port& port, int bit) const {
        if (port.registers.empty()) {
            return false;
        }
        if (kind_ == "stm32") {
            return ((port.registers[0] >> (2 * bit)) & 3U) == 1U;
        }
        return kind_ == "stm32f1" ? ((port.registers[static_cast<std::size_t>(bit / 8)] >> (4 * (bit % 8))) & 3U) != 0
                                  : ((port.registers[kind_ == "nrf52" ? 4 : 2] >> bit) & 1U) != 0;
    }

    void SetPin(const Port& port, int bit, bool isHigh) {
        if (kind_ != "sifive") {
            link_->SetPin(port.number, bit, isHigh);
            return;
        }
        // Renode takes a level only for a pin that is an output. The program stands still meanwhile.
        const std::uint32_t outputs = port.registers.empty() ? 0U : port.registers[2];
        link_->Write(port.address + 8, outputs | 1U << bit);
        link_->SetPin(port.number, bit, isHigh);
        link_->Write(port.address + 8, outputs);
    }

    void SendVolts(int channel, double part) {
        if (own_) {
            own_->SetInput(channel, part);
        } else if (converter_ >= 0) {
            constexpr double kFull = 3.3; // The reference of Renode's converters
            const auto sent = sentVolts_.find(channel);
            if (sent == sentVolts_.end() || std::abs(sent->second - part) > 1.0 / 8192.0) {
                link_->SetVolts(converter_, channel, std::min(part, 1.0) * kFull);
                sentVolts_[channel] = part;
            }
        }
    }

    /// A pin that nothing is connected to is not in the circuit, but its pull-up still makes it high.
    void PullUpLoosePins() {
        for (const auto& [name, port] : ports_) {
            for (int bit = 0; bit < (kind_.starts_with("stm32") ? 16 : 32); ++bit) {
                const bool isLoose = std::ranges::none_of(pins_, [&](const Pin& p) { return p.port == name && p.bit == bit; });
                const bool isHigh = isLoose && StateOf(port, bit) == State::PulledUp;
                if (isHigh != looseHigh_.contains({name, bit})) {
                    SetPin(port, bit, isHigh);
                    isHigh ? static_cast<void>(looseHigh_.insert({name, bit})) : static_cast<void>(looseHigh_.erase({name, bit}));
                }
            }
        }
    }

    void ReadPorts() {
        for (auto& [name, port] : ports_) {
            if (kind_ == "nrf52") {
                port.registers = link_->Read(port.address + 0x504, 5);
                port.pulls = link_->Read(port.address + 0x700, 32);
            } else if (kind_ == "sifive") {
                port.registers = link_->Read(port.address, 17);
                port.registers[4] = link_->Read(kKept, 1)[0]; // Renode does not know the pull-ups.
            } else {
                port.registers = link_->Read(port.address, kind_ == "stm32f1" ? 4 : 6);
                if (kind_ == "stm32f1") {
                    port.pulls = link_->Read(kKept + 4U * static_cast<std::uint32_t>(name - 'A'), 1);
                }
                const std::uint32_t high = port.registers[kind_ == "stm32f1" ? 2 : 4];
                std::uint32_t driven = 0;
                for (int bit = 0; bit < 16; ++bit) {
                    driven |= IsFunction(port, bit) ? 1U << bit : 0U;
                }
                port.isDriven = (port.isDriven | (high & ~port.wasHigh)) & driven;
                port.wasHigh = high;
            }
        }
    }

    /// True when not the program but a part of the chip, such as a timer, decides about an output.
    [[nodiscard]] bool IsFunction(const Port& port, int bit) const {
        if (kind_ == "stm32f1") {
            const auto mode = (port.registers[static_cast<std::size_t>(bit / 8)] >> (4 * (bit % 8))) & 0xFU;
            return (mode & 3U) != 0 && (mode & 8U) != 0;
        }
        return ((port.registers[0] >> (2 * bit)) & 3U) == 2U;
    }

    [[nodiscard]] State StateOf(const Port& port, int bit) const {
        const auto& r = port.registers;
        const auto isSet = [bit](std::uint32_t value) { return ((value >> bit) & 1U) != 0; };
        const auto level = [](bool isHigh) { return isHigh ? State::High : State::Low; };
        const auto pull = [](std::uint32_t up, std::uint32_t down) { return up ? State::PulledUp : down ? State::PulledDown : State::Open; };
        if (kind_ == "sifive") {
            // Input value, input on, output on, output value, pull-up and, at 0x38, pins that the program has given away
            if (isSet(r[14])) {
                return State::Open;
            }
            return isSet(r[2]) ? level(isSet(r[3]) != isSet(r[16])) : pull(isSet(r[4]), 0);
        }
        if (kind_ == "nrf52") {
            const auto settings = port.pulls[static_cast<std::size_t>(bit)];
            const auto pulls = (settings >> 2) & 3U;
            if (!isSet(r[4])) {
                return pull(pulls == 3, pulls == 1);
            }
            const auto drive = (settings >> 8) & 7U;
            const bool isHigh = isSet(r[0]);
            return (isHigh && drive >= 6) || (!isHigh && (drive == 4 || drive == 5)) ? pull(pulls == 3, pulls == 1) : level(isHigh);
        }
        const bool isF1 = kind_ == "stm32f1";
        // What other parts of the chip than timers send, such as a serial port, never rises in
        // Renode's model of the pins. Such a pin is left alone, because it would look like a low one.
        if (IsFunction(port, bit)) {
            return isSet(port.isDriven) ? level(isSet(r[isF1 ? 2 : 4])) : State::Open;
        }
        if (isF1) {
            const auto mode = (r[static_cast<std::size_t>(bit / 8)] >> (4 * (bit % 8))) & 0xFU;
            const bool latch = isSet(port.pulls[0]);
            if ((mode & 3U) == 0) {
                return mode == 8U ? pull(latch, !latch) : State::Open;
            }
            return (mode & 4U) != 0 && latch ? State::Open : level(latch);
        }
        const auto mode = (r[0] >> (2 * bit)) & 3U;
        const auto pulls = (r[3] >> (2 * bit)) & 3U;
        return mode == 1U ? level(isSet(r[4])) : mode == 0U ? pull(pulls == 1U, pulls == 2U) : State::Open;
    }

    std::filesystem::path folder_;
    std::string kind_;
    std::uint32_t firstPort_ = 0;
    std::uint32_t portDistance_ = 0;
    double interval_ = 0.0;
    int serialPorts_ = 0;
    std::map<char, Port> ports_;
    std::optional<Stm32Converter> own_;
    int converter_ = -1;
    std::unique_ptr<RenodeLink> link_;
    bool isOn_ = false;
    bool hasRun_ = false;
    double last_ = 0.0;
    std::map<std::pair<char, int>, bool> sentHigh_;
    std::map<int, double> sentVolts_;
    std::set<std::pair<char, int>> looseHigh_;
};
