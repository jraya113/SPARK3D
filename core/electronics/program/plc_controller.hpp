#pragma once

#include "chip_controller.hpp"

#include "plc_program.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

/// A programmable logic controller. Its tasks start at fixed times, read the inputs and set the outputs.
class PlcController : public ChipController {
public:
    explicit PlcController(const nlohmann::json& j) : ChipController(j), machine_(spark3d::plc::Compile(j.at("plc").get<std::string>())) {
        for (const auto& pin : j.at("pins")) {
            addresses_.push_back(spark3d::plc::ParseAddress(pin.at("address").get<std::string>()).value());
        }
        isHigh_.resize(addresses_.size());
    }

    void Advance(double from, double to, const std::vector<double>& values) override {
        const auto volts = Measure(values);
        if (volts.supply < (isOn_ ? 15.0 : 18.0)) {
            isOn_ = false;
            Release();
            return;
        }
        if (!isOn_) {
            isOn_ = true;
            hasFailed_ = false;
            start_ = from;
            machine_.Restart();
        }
        if (hasFailed_ || start_ + static_cast<double>(machine_.Next()) * 1e-9 > to) {
            return;
        }
        for (std::size_t i = 0; i < pins_.size(); ++i) {
            if (addresses_[i].area != 'I') {
                continue;
            }
            if (addresses_[i].size == 'X') { // Between the two voltages, an input keeps its state.
                isHigh_[i] = pins_[i].volts > (isHigh_[i] ? 5.0 : 15.0);
                machine_.Set(addresses_[i], isHigh_[i] ? 1 : 0);
            } else {
                machine_.Set(addresses_[i], std::llround(std::clamp(pins_[i].volts / kFullVolts, 0.0, 1.0) * kFullCount));
            }
        }
        try {
            while (start_ + static_cast<double>(machine_.Next()) * 1e-9 <= to) {
                machine_.Run();
            }
        } catch (const spark3d::plc::ProgramError& e) {
            hasFailed_ = true;
            notes_.push_back("The program of " + Reference() + " stopped after " + std::to_string(to) + " s, and its outputs are off: " + e.what() + ".");
            Release();
            return;
        }
        for (std::size_t i = 0; i < pins_.size(); ++i) {
            if (addresses_[i].area == 'Q') {
                const auto value = machine_.Get(addresses_[i]);
                pins_[i].highConducts = addresses_[i].size == 'X' ? (value != 0 ? kOutput : 0.0)
                                                                  : static_cast<double>(static_cast<std::uint16_t>(value)) / kFullCount * kFullVolts;
            }
        }
    }

private:
    static constexpr double kOutput = 1.0 / 0.2; // An output that is on has 0.2 Ohm.
    static constexpr double kFullVolts = 10.0;   // Of an analog terminal
    static constexpr double kFullCount = 65535.0; // The same number as in OpenPLC

    spark3d::plc::Machine machine_;
    std::vector<spark3d::plc::Address> addresses_; // Of the pins
    std::vector<bool> isHigh_;
    bool isOn_ = false;
    bool hasFailed_ = false;
    double start_ = 0.0;
};
