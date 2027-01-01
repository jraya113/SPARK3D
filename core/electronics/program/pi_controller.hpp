#pragma once

#include "chip_controller.hpp"
#include "outside_program.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

/// A Raspberry Pi. The computer itself is not simulated: its Python program runs on this one, and
/// pi_board.py keeps it in step with the circuit.
class PiController : public ChipController {
public:
    explicit PiController(const nlohmann::json& j) : ChipController(j) {
        const auto& p = j.at("pi");
        const auto path = [&p](const char* name) {
            const auto text = p.at(name).get<std::string>();
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        };
        python_ = path("program");
        script_ = path("script");
        source_ = path("source");
        settings_ = path("settings");
        interval_ = p.at("interval").get<double>();
        for (const auto& c : p.at("converters")) {
            Converter out{c.at("select").get<int>(), c.at("bits").get<int>(), c.at("inputs").get<std::vector<std::string>>(), c.at("reference").get<std::string>(),
                          c.at("ground").get<std::string>()};
            converters_.push_back(std::move(out));
        }
    }

    void FindNodes(const std::vector<std::string>& names) override {
        ChipController::FindNodes(names);
        const auto place = [&names](const std::string& node) { return static_cast<std::size_t>(std::ranges::find(names, node) - names.begin()); };
        for (auto& c : converters_) {
            c.places.clear();
            for (const auto& input : c.inputs) {
                c.places.push_back(place(input));
            }
            c.referencePlace = place(c.reference);
            c.groundPlace = place(c.ground);
        }
    }

    void Advance(double from, double to, const std::vector<double>& values) override {
        for (auto& display : displays_) {
            display.Supply(values);
        }
        Run(from, to, values);
        for (auto& display : displays_) {
            display.Look(to);
        }
    }

private:
    static constexpr double kPull = 1.0 / 50000.0;
    static constexpr double kNever = 1e30;

    /// An MCP3008 or one of its relatives
    struct Converter {
        int select;
        int bits;
        std::vector<std::string> inputs;
        std::string reference;
        std::string ground;
        std::vector<std::size_t> places{};
        std::size_t referencePlace = 0;
        std::size_t groundPlace = 0;
    };
    struct Pulses {
        double hertz = 0.0; // 0: none
        double share = 0.0;
        double start = 0.0;
    };

    void Run(double from, double to, const std::vector<double>& values) {
        const auto volts = Measure(values);
        if (volts.supply < (program_ ? 2.6 : 2.9)) {
            if (program_) {
                program_.reset();
                states_.clear();
                pulses_ = {};
            }
            Release();
            return;
        }
        std::uint32_t high = 0;
        for (const auto& pin : pins_) {
            // A pin whose voltage is in between keeps its level, as with the real ones.
            const std::uint32_t mask = 1U << pin.bit;
            high |= pin.volts > volts.supply * ((high_ & mask) != 0 ? 0.4 : 0.6) ? mask : 0U;
        }
        if (!program_) {
            Start();
            last_ = from;
            next_ = 0.0;
        }
        // The program is only asked when it wants to go on or when it can notice something. An
        // exchange takes longer than a step of the circuit.
        if (to - last_ >= interval_ * 0.999 && (to >= next_ || high != high_)) {
            high_ = high;
            Exchange(to, values);
            last_ = to;
        }
        Drive(to);
    }

    void Start() {
        program_ = std::make_unique<OutsideProgram>("Python");
#ifdef _WIN32
        const OutsideProgram::Arguments arguments{L"-B", L"-X", L"utf8", script_.wstring(), std::to_wstring(program_->Port()), source_.wstring(), settings_.wstring()};
#else
        const OutsideProgram::Arguments arguments{"-B", "-X", "utf8", script_.string(), std::to_string(program_->Port()), source_.string(), settings_.string()};
#endif
        program_->Start(python_, arguments, source_.parent_path(), "Python did not start the program of " + Reference() + ". Spark Designer needs Python 3.9 or later");
    }

    void Exchange(double to, const std::vector<double>& values) {
        nlohmann::json answer = program_->Ask({{"now", std::llround(to * 1e9)}, {"high", high_}});
        while (!answer.contains("pins")) {
            answer = program_->Ask(Reply(answer, values));
        }
        AddSerial(answer.value("serial", std::string()));
        if (const auto note = answer.value("note", std::string()); !note.empty()) {
            notes_.push_back(Reference() + ": " + note);
        }
        states_ = answer.at("pins").get<std::string>();
        pulses_ = {};
        for (const auto& p : answer.at("pwm")) {
            pulses_.at(p.at(0).get<std::size_t>()) = {p.at(1).get<double>(), p.at(2).get<double>(), p.at(3).get<double>() * 1e-9};
        }
        const auto& next = answer.at("next");
        next_ = next.is_null() ? kNever : next.get<double>() * 1e-9;
    }

    /// What happens at once: transfers to displays and from converters.
    [[nodiscard]] nlohmann::json Reply(const nlohmann::json& question, const std::vector<double>& values) {
        if (question.contains("falls")) {
            const int pin = question.at("falls").get<int>();
            const auto levels = question.at("high").get<std::uint32_t>();
            for (auto& display : displays_) {
                if (display.Address() < 0 && display.EnableBit() == pin) {
                    display.EnableFalls([levels](char, int bit) { return (levels >> bit & 1U) != 0; });
                }
            }
            return nlohmann::json::object();
        }
        const auto bytes = question.at("write").get<std::vector<int>>();
        if (question.contains("i2c")) {
            const int address = question.at("i2c").get<int>();
            bool isHeard = false;
            for (auto& display : displays_) {
                if (display.Hears(address)) {
                    isHeard = true;
                    display.Start(address);
                    for (const int byte : bytes) {
                        display.Byte(address, byte);
                    }
                }
            }
            return {{"ok", isHeard}, {"read", std::vector<int>(question.at("read").get<std::size_t>())}};
        }
        std::vector<int> read(bytes.size());
        for (const auto& converter : converters_) {
            if (converter.select == question.at("spi").get<int>()) {
                read = Convert(converter, bytes, values);
            }
        }
        return {{"read", read}};
    }

    /// The converter waits for a 1. Then come four bits that choose the input, a pause of one and a
    /// half bits, a 0 and the value.
    static std::vector<int> Convert(const Converter& converter, const std::vector<int>& bytes, const std::vector<double>& values) {
        const auto at = [&values](std::size_t place) { return place < values.size() ? values[place] : 0.0; };
        const std::size_t count = bytes.size() * 8;
        const auto sent = [&bytes](std::size_t bit) { return bit / 8 < bytes.size() && (bytes[bit / 8] >> (7 - bit % 8) & 1) != 0; };
        std::vector<int> out(bytes.size());
        std::size_t start = 0;
        while (start < count && !sent(start)) {
            ++start;
        }
        std::size_t channel = 0;
        for (std::size_t i = 2; i < 5; ++i) {
            channel = channel * 2 + (sent(start + i) ? 1 : 0);
        }
        channel %= converter.places.size();
        double volts = at(converter.places[channel]) - at(converter.groundPlace);
        if (!sent(start + 1)) { // The difference of two inputs
            volts = at(converter.places[channel]) - at(converter.places[channel ^ 1U]);
        }
        const double reference = at(converter.referencePlace) - at(converter.groundPlace);
        const double most = std::exp2(converter.bits);
        const auto value = static_cast<unsigned>(reference > 0.1 ? std::clamp(std::floor(volts / reference * most), 0.0, most - 1.0) : 0.0);
        for (int i = 0; i < converter.bits; ++i) {
            const std::size_t bit = start + 7 + static_cast<std::size_t>(i);
            if (bit < count && (value >> (converter.bits - 1 - i) & 1U) != 0) {
                out[bit / 8] |= 1 << (7 - bit % 8);
            }
        }
        return out;
    }

    /// Sets how well the pins conduct. Pulses are made here, because their edges come more often
    /// than the program is asked.
    void Drive(double time) {
        for (auto& pin : pins_) {
            const auto bit = static_cast<std::size_t>(pin.bit);
            // Until the program starts, the pins are as the chip sets them.
            char state = bit < states_.size() ? states_[bit] : pin.bit < 9 ? '3' : '4';
            if (state == 'p') {
                const auto& pulses = pulses_.at(bit);
                const double turns = (time - pulses.start) * pulses.hertz;
                state = turns - std::floor(turns) < pulses.share ? '1' : '0';
            }
            pin.highConducts = state == '1' ? kStrong : state == '3' ? kPull : 0.0;
            pin.lowConducts = state == '0' ? kStrong : state == '4' ? kPull : 0.0;
        }
    }

    std::filesystem::path python_;
    std::filesystem::path script_;
    std::filesystem::path source_;
    std::filesystem::path settings_;
    double interval_ = 0.0;
    std::vector<Converter> converters_;
    std::unique_ptr<OutsideProgram> program_; // While the supply is on
    std::string states_;
    std::array<Pulses, 32> pulses_{};
    std::uint32_t high_ = 0;
    double last_ = 0.0;
    double next_ = 0.0; // When the program goes on
};
