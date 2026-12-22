#pragma once

#include "chip_controller.hpp"
#include "outside_program.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

/// An RP2040, the chip of the Raspberry Pi Pico. pico_chip.mjs simulates it, which Node.js runs.
class PicoController : public ChipController {
public:
    explicit PicoController(const nlohmann::json& j) : ChipController(j) {
        const auto& p = j.at("pico");
        const auto path = [&p](const char* name) {
            const auto text = p.at(name).get<std::string>();
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        };
        interval_ = p.at("interval").get<double>();
        for (const auto& pin : pins_) {
            used_ |= 1U << pin.bit;
        }
#ifdef _WIN32
        const OutsideProgram::Arguments arguments{path("script").wstring(), std::to_wstring(program_.Port()), path("library").wstring(), path("image").wstring()};
#else
        const OutsideProgram::Arguments arguments{path("script").string(), std::to_string(program_.Port()), path("library").string(), path("image").string()};
#endif
        program_.Start(path("program"), arguments, path("image").parent_path(), "Node.js did not start the program of the chip. SPARK3D needs Node.js 18 or later");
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
                Ask({{"restart", true}});
            }
        }
        // An exchange takes longer than a step of the circuit.
        if (to - last_ < interval_) {
            return;
        }
        const double reference = volts.reference > 0.5 ? volts.reference : volts.supply;
        std::array<int, 4> analog{};
        for (const auto& pin : pins_) {
            // A pin whose voltage is in between keeps its level, as with the real ones.
            const std::uint32_t mask = 1U << pin.bit;
            const bool isHigh = pin.volts > volts.supply * ((high_ & mask) != 0 ? 0.4 : 0.6);
            high_ = isHigh ? high_ | mask : high_ & ~mask;
            if (pin.channel >= 0) {
                analog.at(static_cast<std::size_t>(pin.channel)) = static_cast<int>(std::clamp(pin.volts / reference * 4096.0, 0.0, 4095.0));
            }
        }
        const auto answer = Ask({{"run", std::round((to - last_) * 1e9)}, {"high", high_}, {"used", used_}, {"analog", analog}});
        last_ = to;
        hasRun_ = true;
        AddSerial(answer.value("serial", std::string()));
        if (const auto note = answer.value("note", std::string()); !note.empty()) {
            notes_.push_back(Reference() + ": " + note);
        }
        const auto states = answer.at("pins").get<std::string>();
        for (auto& pin : pins_) {
            const char state = states.at(static_cast<std::size_t>(pin.bit));
            // Low, high, open, pulled up, pulled down, or pulled to where it is
            const bool isHeldHigh = state == '5' && (high_ >> pin.bit & 1U) != 0;
            pin.highConducts = state == '1' ? kStrong : state == '3' || isHeldHigh ? kPull : 0.0;
            pin.lowConducts = state == '0' ? kStrong : state == '4' || (state == '5' && !isHeldHigh) ? kPull : 0.0;
        }
    }

private:
    static constexpr double kPull = 1.0 / 55000.0;

    nlohmann::json Ask(const nlohmann::json& request) {
        const std::string line = request.dump() + '\n';
        program_.Send({reinterpret_cast<const std::uint8_t*>(line.data()), line.size()});
        std::string answer;
        std::array<std::uint8_t, 4096> part{};
        while (!answer.ends_with('\n')) {
            const auto got = program_.Read(part.data(), part.size());
            answer.append(reinterpret_cast<const char*>(part.data()), got);
        }
        auto out = nlohmann::json::parse(answer);
        if (const auto error = out.find("error"); error != out.end()) {
            throw std::runtime_error("The program of " + Reference() + " did something that cannot be simulated: " + error->get<std::string>());
        }
        return out;
    }

    OutsideProgram program_{"The simulation of the chip"};
    double interval_ = 0.0;
    std::uint32_t used_ = 0;
    std::uint32_t high_ = 0;
    bool isOn_ = false;
    bool hasRun_ = false;
    double last_ = 0.0;
};
