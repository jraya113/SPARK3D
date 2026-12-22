#include "spark3d/rocketry/motor.hpp"

#include "xml_reader.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <utility>

namespace spark3d::rocketry {

namespace {

std::vector<std::string> Words(std::string_view line) {
    std::istringstream in{std::string(line)};
    std::vector<std::string> words;
    for (std::string word; in >> word;) {
        words.push_back(word);
    }
    return words;
}

/// "3-5-7" or "3,5,7". Letters such as "P" (plugged, no charge) give no delay.
std::vector<double> ReadDelays(std::string_view text) {
    std::vector<double> delays;
    std::string part;
    const auto finish = [&] {
        if (const auto value = ToNumber(part); value && *value >= 0.0) {
            delays.push_back(*value);
        }
        part.clear();
    };
    for (const char c : text) {
        if (c == '-' || c == ',') {
            finish();
        } else {
            part += c;
        }
    }
    finish();
    return delays;
}

/// Puts the thrust in order and checks the numbers. Returns what is wrong, or nothing.
std::string Finish(Motor& motor) {
    if (!(motor.diameter > 0.0) || !(motor.length > 0.0)) {
        return "its size is missing";
    }
    if (!(motor.propellantMass > 0.0) || motor.totalMass < motor.propellantMass) {
        return "its weights don't fit together";
    }
    auto& curve = motor.curve;
    const bool negative = std::any_of(curve.begin(), curve.end(), [](const ThrustPoint& p) {
        return p.thrust < 0.0 || p.time < 0.0;
    });
    if (negative) {
        return "its thrust has negative numbers";
    }
    for (std::size_t i = 1; i < curve.size(); ++i) {
        if (curve[i].time < curve[i - 1].time) {
            return "its times are out of order";
        }
    }
    if (curve.empty() || curve.front().time > 0.0) {
        curve.insert(curve.begin(), ThrustPoint{});
    }
    while (curve.size() > 2 && curve.back().thrust == 0.0 && curve[curve.size() - 2].thrust == 0.0) {
        curve.pop_back();
    }
    if (curve.back().thrust > 0.0) {
        curve.push_back({curve.back().time + 0.001, 0.0});
    }
    return motor.TotalImpulse() > 0.0 ? std::string{} : "it has no thrust";
}

} // namespace

double Motor::BurnTime() const { return curve.empty() ? 0.0 : curve.back().time; }

double Motor::Thrust(double time) const {
    if (curve.empty() || time < 0.0 || time >= curve.back().time) {
        return 0.0;
    }
    const auto after = std::upper_bound(curve.begin(), curve.end(), time,
                                        [](double t, const ThrustPoint& p) { return t < p.time; });
    if (after == curve.begin()) {
        return after->thrust;
    }
    const auto before = after - 1;
    return before->thrust
           + (after->thrust - before->thrust) * (time - before->time) / (after->time - before->time);
}

double Motor::Impulse(double time) const {
    double impulse = 0.0;
    for (std::size_t i = 1; i < curve.size() && curve[i - 1].time < time; ++i) {
        const double end = std::min(time, curve[i].time);
        const double thrust = end < curve[i].time ? Thrust(end) : curve[i].thrust;
        impulse += (curve[i - 1].thrust + thrust) / 2.0 * (end - curve[i - 1].time);
    }
    return impulse;
}

double Motor::TotalImpulse() const { return Impulse(BurnTime()); }

double Motor::AverageThrust() const { return BurnTime() > 0.0 ? TotalImpulse() / BurnTime() : 0.0; }

double Motor::PeakThrust() const {
    double peak = 0.0;
    for (const ThrustPoint& p : curve) {
        peak = std::max(peak, p.thrust);
    }
    return peak;
}

double Motor::Mass(double time) const {
    const double total = TotalImpulse();
    return total > 0.0 ? totalMass - propellantMass * Impulse(time) / total : totalMass;
}

std::string Motor::ImpulseClass() const {
    const double impulse = TotalImpulse();
    if (impulse <= 0.625) {
        return "1/4A";
    }
    if (impulse <= 1.25) {
        return "1/2A";
    }
    int step = 0;
    for (double limit = 2.5; impulse > limit && step < 51; limit *= 2.0) {
        ++step;
    }
    std::string letters;
    if (step >= 26) {
        letters += 'A';
        step -= 26;
    }
    letters += static_cast<char>('A' + step);
    return letters;
}

MotorFile ReadRaspMotors(std::string_view text) {
    MotorFile file;
    std::optional<Motor> current;
    int line = 0;
    int start = 0;
    const auto finish = [&] {
        if (!current) {
            return;
        }
        if (const std::string wrong = Finish(*current); wrong.empty()) {
            file.motors.push_back(std::move(*current));
        } else {
            file.problems.push_back("Line " + std::to_string(start) + ": the motor \"" + current->name
                                    + "\" was left out, because " + wrong + ".");
        }
        current.reset();
    };
    while (!text.empty()) {
        const std::size_t end = text.find_first_of("\r\n");
        std::string_view content = text.substr(0, end);
        const bool windowsEnd = end != std::string_view::npos && text.substr(end).starts_with("\r\n");
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + (windowsEnd ? 2 : 1));
        ++line;
        if (content.starts_with("\xEF\xBB\xBF")) {
            content.remove_prefix(3);
        }
        content = content.substr(0, content.find(';'));
        const std::vector<std::string> words = Words(content);
        if (words.empty()) {
            continue;
        }
        // A thrust line has two numbers. A motor starts with its name, sizes and weights.
        if (words.size() == 2 && current) {
            const auto time = ToNumber(words[0]);
            const auto thrust = ToNumber(words[1]);
            if (time && thrust) {
                current->curve.push_back({*time, *thrust});
                continue;
            }
        }
        if (words.size() >= 6) {
            const auto diameter = ToNumber(words[1]);
            const auto length = ToNumber(words[2]);
            const auto propellant = ToNumber(words[4]);
            const auto total = ToNumber(words[5]);
            if (diameter && length && propellant && total) {
                finish();
                start = line;
                Motor motor;
                motor.name = words[0];
                motor.diameter = *diameter / 1000.0;
                motor.length = *length / 1000.0;
                motor.delays = ReadDelays(words[3]);
                motor.propellantMass = *propellant;
                motor.totalMass = *total;
                for (std::size_t i = 6; i < words.size(); ++i) {
                    motor.manufacturer += (i > 6 ? " " : "") + words[i];
                }
                current = std::move(motor);
                continue;
            }
        }
        file.problems.push_back("Line " + std::to_string(line) + " can't be read.");
    }
    finish();
    return file;
}

MotorFile ReadRockSimMotors(std::string_view text) {
    MotorFile file;
    std::optional<Motor> current;
    const auto number = [](const Tag& tag, std::string_view key) {
        const auto found = tag.attributes.find(key);
        return found == tag.attributes.end() ? 0.0 : ToNumber(found->second).value_or(-1.0);
    };
    const auto word = [](const Tag& tag, std::string_view key) {
        const auto found = tag.attributes.find(key);
        return found == tag.attributes.end() ? std::string{} : found->second;
    };
    const auto finish = [&] {
        if (!current) {
            return;
        }
        if (const std::string wrong = Finish(*current); wrong.empty()) {
            file.motors.push_back(std::move(*current));
        } else {
            file.problems.push_back("The motor \"" + current->name + "\" was left out, because " + wrong + ".");
        }
        current.reset();
    };
    std::size_t at = 0;
    while (const auto tag = NextTag(text, at)) {
        if (tag->name == "engine") {
            finish();
            if (!tag->closing) {
                Motor motor;
                motor.name = word(*tag, "code");
                motor.manufacturer = word(*tag, "mfg");
                motor.diameter = number(*tag, "dia") / 1000.0;
                motor.length = number(*tag, "len") / 1000.0;
                motor.propellantMass = number(*tag, "propWt") / 1000.0;
                motor.totalMass = number(*tag, "initWt") / 1000.0;
                motor.delays = ReadDelays(word(*tag, "delays"));
                current = std::move(motor);
            }
        } else if (tag->name == "eng-data" && current && !tag->closing) {
            current->curve.push_back({number(*tag, "t"), number(*tag, "f")});
        }
    }
    finish();
    if (file.motors.empty() && file.problems.empty()) {
        file.problems.emplace_back("The file has no motors.");
    }
    return file;
}

} // namespace spark3d::rocketry
