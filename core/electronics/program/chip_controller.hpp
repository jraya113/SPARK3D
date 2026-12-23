#pragma once

#include "circuit_display.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

/// A microcontroller whose program runs in step with the circuit. The circuit simulator can take a
/// step back, a program cannot. So a program only advances to times that the circuit has accepted,
/// and its pins act on the circuit from there on.
class ChipController {
public:
    explicit ChipController(const nlohmann::json& j)
        : reference_(j.at("reference").get<std::string>()), supply_(j.at("supply").get<std::string>()), ground_(j.at("ground").get<std::string>()),
          analogReference_(j.at("analogReference").get<std::string>()) {
        for (const auto& p : j.at("pins")) {
            pins_.push_back({p.at("port").get<std::string>().at(0), p.at("bit").get<int>(), p.at("channel").get<int>(),
                             p.at("node").get<std::string>(), p.at("high").get<std::string>(), p.at("low").get<std::string>()});
        }
    }
    virtual ~ChipController() = default;
    ChipController(const ChipController&) = delete;
    ChipController& operator=(const ChipController&) = delete;

    /// Sets the value of one of the sources of the pins. Returns false when it is not one of them.
    bool Source(const char* name, double& value) const {
        for (const auto& pin : pins_) {
            if (pin.high == name) {
                value = pin.highConducts;
                return true;
            }
            if (pin.low == name) {
                value = pin.lowConducts;
                return true;
            }
        }
        return false;
    }

    /// Finds the places of the nodes in the values of a step.
    virtual void FindNodes(const std::vector<std::string>& names) {
        const auto place = [&names](const std::string& node) { return static_cast<std::size_t>(std::ranges::find(names, node) - names.begin()); };
        supplyPlace_ = place(supply_);
        groundPlace_ = place(ground_);
        referencePlace_ = place(analogReference_);
        for (auto& pin : pins_) {
            pin.place = place(pin.node);
        }
        for (auto& display : displays_) {
            display.FindNodes(names);
        }
    }

    /// Adds a display that the program writes to. Only some chips can have them.
    virtual void AddDisplay(const nlohmann::json& j) { displays_.emplace_back(j); }
    [[nodiscard]] std::vector<Display>& Displays() { return displays_; }

    virtual void Advance(double from, double to, const std::vector<double>& values) = 0;
    /// Called after the last step.
    virtual void Finish() {}

    [[nodiscard]] const std::string& Reference() const { return reference_; }
    [[nodiscard]] const std::string& Serial() const { return serial_; }
    [[nodiscard]] const std::vector<std::string>& Notes() const { return notes_; }

protected:
    static constexpr double kStrong = 1.0 / 25.0; // A pin that is switched on has about 25 Ohm.
    static constexpr double kWeak = 1.0 / 35000.0;

    struct Pin {
        char port;
        int bit;
        int channel;
        std::string node;
        std::string high;
        std::string low;
        std::size_t place = 0;
        double volts = 0.0;        // From the ground of the chip
        double highConducts = 0.0; // In siemens
        double lowConducts = 0.0;
    };
    struct Volts {
        double supply;
        double reference;
    };

    /// Reads the voltages of the chip and of its pins.
    Volts Measure(const std::vector<double>& values) {
        // Node 0 is not in the list. It is the ground of the whole circuit.
        const auto at = [&values](std::size_t place) { return place < values.size() ? values[place] : 0.0; };
        const double ground = at(groundPlace_);
        for (auto& pin : pins_) {
            pin.volts = at(pin.place) - ground;
        }
        return {at(supplyPlace_) - ground, at(referencePlace_) - ground};
    }

    [[nodiscard]] double Ground(const std::vector<double>& values) const { return groundPlace_ < values.size() ? values[groundPlace_] : 0.0; }

    void Release() {
        for (auto& pin : pins_) {
            pin.highConducts = pin.lowConducts = 0.0;
        }
    }

    void AddSerial(std::string_view text) {
        constexpr std::size_t kMostText = 1 << 20;
        if (serial_.size() < kMostText) {
            serial_.append(text);
        }
    }

    std::vector<Pin> pins_;
    std::vector<std::string> notes_;
    std::vector<Display> displays_;

private:
    std::string reference_;
    std::string supply_;
    std::string ground_;
    std::string analogReference_;
    std::size_t supplyPlace_ = 0;
    std::size_t groundPlace_ = 0;
    std::size_t referencePlace_ = 0;
    std::string serial_;
};
