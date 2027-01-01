#pragma once

#include "spark3d/calculators/calculators.hpp"

#include <cmath>
#include <numbers>

// What the calculators share.
namespace spark3d::calculators {

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kPoisson = 0.3;

using Outcome = kernel::Result<Answer>;

/// The values were completed before, so every input has one.
class In {
public:
    explicit In(const Values& values)
        : values_(values) {}
    double operator[](std::string_view key) const { return values_.find(key)->second; }
    [[nodiscard]] int Whole(std::string_view key) const { return static_cast<int>(std::lround((*this)[key])); }

private:
    const Values& values_;
};

[[nodiscard]] inline Output Out(std::string label, double value, std::string unit = {}) {
    return {std::move(label), value, std::move(unit), Verdict::None, {}};
}
/// A safety factor, which should be at least `wanted`.
[[nodiscard]] inline Output Safety(std::string label, double factor, double wanted) {
    return {std::move(label), factor, {}, factor >= wanted ? Verdict::Good : Verdict::Bad, {}};
}
/// Something that should not be above `limit`.
[[nodiscard]] inline Output AtMost(std::string label, double value, std::string unit, double limit) {
    return {std::move(label), value, std::move(unit), value <= limit ? Verdict::Good : Verdict::Bad, {}};
}

[[nodiscard]] inline Input Choice(std::string key, std::string label, std::vector<std::string> choices, int usual = 0) {
    Input input;
    input.key = std::move(key);
    input.label = std::move(label);
    input.usual = usual;
    input.most = static_cast<double>(choices.size()) - 1.0;
    input.choices = std::move(choices);
    return input;
}
[[nodiscard]] inline Input Number(std::string key, std::string label, std::string unit, double usual, double least = 0.0,
                                  double most = 1.0e9, Source source = Source::None) {
    Input input;
    input.key = std::move(key);
    input.label = std::move(label);
    input.unit = std::move(unit);
    input.usual = usual;
    input.least = least;
    input.most = most;
    input.source = source;
    return input;
}
[[nodiscard]] inline Input When(Input input, std::string choice, std::vector<int> values) {
    input.needs = std::move(choice);
    input.needsOneOf = std::move(values);
    return input;
}
[[nodiscard]] inline Input Tip(Input input, std::string tip) {
    input.tip = std::move(tip);
    return input;
}
[[nodiscard]] inline Input Yield() { return Number("yield", "Yield strength", "MPa", 235.0, 0.1, 1.0e5, Source::Yield); }
[[nodiscard]] inline Input Elasticity() { return Number("elasticity", "Modulus of elasticity", "MPa", 210000.0, 0.1, 2.0e6, Source::Elasticity); }
[[nodiscard]] inline Input Wanted(double usual = 1.5) { return Number("wanted", "Wanted safety factor", "", usual, 1.0, 100.0); }

inline constexpr double kLeastLength = 0.001; // mm

[[nodiscard]] std::vector<Calculator> LoadCalculators();
[[nodiscard]] std::vector<Calculator> JointCalculators();
[[nodiscard]] std::vector<Calculator> DriveCalculators();
[[nodiscard]] std::vector<Calculator> VehicleCalculators();

} // namespace spark3d::calculators
