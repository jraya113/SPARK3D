#include "spark3d/rocketry/flight_setup.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>

namespace spark3d::rocketry {

namespace {

constexpr const char* kRail = "rail";
constexpr const char* kSite = "site";
constexpr const char* kWind = "wind";
constexpr const char* kWindFrom = "wind_from";
constexpr const char* kTilt = "tilt";
constexpr const char* kTiltTo = "tilt_to";
constexpr const char* kDelay = "delay";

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

} // namespace

LaunchConditions FlightSetup::Conditions() const {
    LaunchConditions conditions;
    conditions.railLength = railLength;
    conditions.siteHeight = siteHeight;
    return conditions;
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
    if (setup.motor) {
        out << WriteRaspMotor(*setup.motor);
    }
    return std::move(out).str();
}

FlightSetup ReadFlightSetup(std::string_view text) {
    FlightSetup setup;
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
        }
    }
    auto motors = ReadRaspMotors(text).motors;
    if (!motors.empty()) {
        setup.motor = std::move(motors.front());
    }
    return setup;
}

} // namespace spark3d::rocketry
