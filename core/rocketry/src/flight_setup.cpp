#include "spark3d/rocketry/flight_setup.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::rocketry {

namespace {

constexpr const char* kRail = "rail";
constexpr const char* kSite = "site";
constexpr const char* kWind = "wind";
constexpr const char* kWindFrom = "wind_from";
constexpr const char* kTilt = "tilt";
constexpr const char* kTiltTo = "tilt_to";
constexpr const char* kDelay = "delay";
constexpr const char* kNoMotor = "no_motor"; // The first motor below belongs to a stage that drops off.
constexpr const char* kStage = "stage";      // Has a motor (1 or 0), delay of the drop, delay of the next motor
constexpr const char* kSide = "side";        // The same for side boosters, whose motors come last
constexpr std::size_t kMostStages = 20;

std::ostringstream Writer() {
    std::ostringstream out;
    out.imbue(std::locale::classic()); // A decimal point, whatever the language of the computer
    out.precision(std::numeric_limits<double>::max_digits10);
    return out;
}

std::string OneWord(std::string text) {
    std::replace_if(text.begin(), text.end(), [](char c) { return c == ' ' || c == '\t' || c == ';'; }, '_');
    return text.empty() ? "motor" : text;
}

/// How many of them have to be written. The last ones without any settings are left out.
std::size_t Used(const std::vector<FlightSetup::Stage>& stages) {
    auto count = stages.size();
    while (count > 0 && !stages[count - 1].motor && stages[count - 1].dropDelay == 0.0
           && stages[count - 1].lightDelay == 0.0) {
        --count;
    }
    return count;
}

} // namespace

LaunchConditions FlightSetup::Conditions() const {
    LaunchConditions conditions;
    conditions.railLength = railLength;
    conditions.siteHeight = siteHeight;
    return conditions;
}

const Motor* FlightSetup::MotorOf(int stage) const {
    const auto& chosen = [&]() -> const std::optional<Motor>& {
        static const std::optional<Motor> kNone;
        const auto index = static_cast<std::size_t>(std::max(stage, 1)) - 1;
        return stage <= 0 ? motor : index < boosters.size() ? boosters[index].motor : kNone;
    }();
    return chosen ? &*chosen : nullptr;
}

FlightSetup::Stage& FlightSetup::BoosterOf(int stage) {
    const auto index = static_cast<std::size_t>(std::max(stage, 1)) - 1;
    if (index >= boosters.size()) {
        boosters.resize(index + 1);
    }
    return boosters[index];
}

const Motor* FlightSetup::SideMotor(int side) const {
    const auto index = static_cast<std::size_t>(std::max(side, 0));
    return index < sides.size() && sides[index].motor ? &*sides[index].motor : nullptr;
}

FlightSetup::Stage& FlightSetup::SideOf(int side) {
    const auto index = static_cast<std::size_t>(std::max(side, 0));
    if (index >= sides.size()) {
        sides.resize(index + 1);
    }
    return sides[index];
}

std::optional<MotorPlan> FlightSetup::Plan(const RocketDesign& design) const {
    auto plan = Plan(design.StageCount());
    for (std::size_t i = 0; plan && i < design.sides.size(); ++i) {
        const Stage side = i < sides.size() ? sides[i] : Stage{};
        plan->sides.push_back({side.motor, side.dropDelay, side.lightDelay});
    }
    return plan;
}

std::optional<MotorPlan> FlightSetup::Plan(int stages) const {
    MotorPlan plan;
    for (int i = 0; i < stages; ++i) {
        const Motor* chosen = MotorOf(i);
        if (!chosen) {
            return std::nullopt;
        }
        if (i == 0) {
            plan.top = *chosen;
        } else {
            const Stage& stage = boosters[static_cast<std::size_t>(i) - 1];
            plan.boosters.push_back({*chosen, stage.dropDelay, stage.lightDelay});
        }
    }
    return plan;
}

std::string WriteRaspMotor(const Motor& motor) {
    auto out = Writer();
    out << OneWord(motor.name) << ' ' << motor.diameter * 1000.0 << ' ' << motor.length * 1000.0 << ' ';
    if (motor.delays.empty()) {
        out << 'P'; // No ejection charge
    }
    for (std::size_t i = 0; i < motor.delays.size(); ++i) {
        out << (i ? "-" : "") << motor.delays[i];
    }
    out << ' ' << motor.propellantMass << ' ' << motor.totalMass << ' '
        << (motor.manufacturer.empty() ? "unknown" : motor.manufacturer) << '\n';
    for (const ThrustPoint& p : motor.curve) {
        out << "   " << p.time << ' ' << p.thrust << '\n';
    }
    return std::move(out).str();
}

std::string WriteFlightSetup(const FlightSetup& setup) {
    auto out = Writer();
    out << "; " << kRail << ' ' << setup.railLength << "\n; " << kSite << ' ' << setup.siteHeight << '\n';
    const auto write = [&](const char* name, double value) {
        if (value != 0.0) {
            out << "; " << name << ' ' << value << '\n';
        }
    };
    write(kWind, setup.windSpeed);
    write(kWindFrom, setup.windFrom);
    write(kTilt, setup.railTilt);
    write(kTiltTo, setup.railDirection);
    if (setup.ejectionDelay) {
        out << "; " << kDelay << ' ' << *setup.ejectionDelay << '\n';
    }
    const auto stages = Used(setup.boosters);
    const auto sides = Used(setup.sides);
    if (stages + sides > 0 && !setup.motor) {
        out << "; " << kNoMotor << " 1\n";
    }
    const auto settings = [&out](const char* name, const FlightSetup::Stage& stage) {
        out << "; " << name << ' ' << (stage.motor ? 1 : 0) << ' ' << stage.dropDelay << ' ' << stage.lightDelay << '\n';
    };
    for (std::size_t i = 0; i < stages; ++i) {
        settings(kStage, setup.boosters[i]);
    }
    for (std::size_t i = 0; i < sides; ++i) {
        settings(kSide, setup.sides[i]);
    }
    if (setup.motor) {
        out << WriteRaspMotor(*setup.motor);
    }
    for (const auto& [all, count] : {std::pair{&setup.boosters, stages}, std::pair{&setup.sides, sides}}) {
        for (std::size_t i = 0; i < count; ++i) {
            if ((*all)[i].motor) {
                out << WriteRaspMotor(*(*all)[i].motor);
            }
        }
    }
    return std::move(out).str();
}

FlightSetup ReadFlightSetup(std::string_view text) {
    FlightSetup setup;
    bool hasTop = true;
    std::vector<bool> hasMotor;
    std::vector<bool> sideHasMotor;
    std::istringstream lines{std::string(text)};
    for (std::string line; std::getline(lines, line) && line.starts_with(';');) {
        std::istringstream words(line.substr(1));
        words.imbue(std::locale::classic());
        std::string name;
        double value = 0.0;
        if (!(words >> name >> value) || !std::isfinite(value)) {
            continue;
        }
        if (name == kRail && value > 0.0) {
            setup.railLength = value;
        } else if (name == kSite) {
            setup.siteHeight = value;
        } else if (name == kWind && value >= 0.0) {
            setup.windSpeed = value;
        } else if (name == kWindFrom) {
            setup.windFrom = value;
        } else if (name == kTilt && value >= 0.0) {
            setup.railTilt = value;
        } else if (name == kTiltTo) {
            setup.railDirection = value;
        } else if (name == kDelay && value >= 0.0) {
            setup.ejectionDelay = value;
        } else if (name == kNoMotor) {
            hasTop = false;
        } else if ((name == kStage && setup.boosters.size() < kMostStages)
                   || (name == kSide && setup.sides.size() < kMostStages)) {
            FlightSetup::Stage stage;
            const auto seconds = [](double v) { return std::isfinite(v) && v > 0.0 ? v : 0.0; };
            if (double drop = 0.0, light = 0.0; words >> drop >> light) {
                stage.dropDelay = seconds(drop);
                stage.lightDelay = seconds(light);
            }
            const bool isSide = name == kSide;
            (isSide ? sideHasMotor : hasMotor).push_back(value != 0.0);
            (isSide ? setup.sides : setup.boosters).push_back(std::move(stage));
        }
    }
    auto motors = ReadRaspMotors(text).motors;
    std::size_t next = 0;
    if (hasTop && next < motors.size()) {
        setup.motor = std::move(motors[next++]);
    }
    const auto fill = [&](std::vector<FlightSetup::Stage>& stages, const std::vector<bool>& has) {
        for (std::size_t i = 0; i < has.size(); ++i) {
            if (has[i] && next < motors.size()) {
                stages[i].motor = std::move(motors[next++]);
            }
        }
    };
    fill(setup.boosters, hasMotor);
    fill(setup.sides, sideHasMotor);
    return setup;
}

} // namespace spark3d::rocketry
