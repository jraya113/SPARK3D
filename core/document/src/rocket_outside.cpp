#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/generators/rocket_shapes.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

using Out = kernel::Result<kernel::Shape>;

constexpr double kPerMeter = 1000.0; // Millimeters
constexpr double kDegrees = 180.0 / std::numbers::pi;

/// Adds the solids of one rocket with its nose tip at the origin. Returns what went wrong.
std::string AddSolids(const rocketry::RocketDesign& design, std::vector<kernel::Shape>& solids) {
    const auto add = [&solids](const Out& solid, double start) {
        const auto placed = solid ? kernel::TranslateShape(solid.value, {0.0, 0.0, -kPerMeter * start}) : solid;
        if (placed) {
            solids.push_back(placed.value);
        }
        return placed.error;
    };
    double start = 0.0;
    for (auto section : design.body) {
        section.wallThickness = std::max(section.foreRadius, section.aftRadius); // Solid
        if (auto error = add(generators::MakeRocketSection(section), start); !error.empty()) {
            return error;
        }
        start += section.length;
    }
    for (const auto& fins : design.fins) {
        const double radius = design.RadiusAt(fins.position + 0.5 * fins.RootChord());
        for (int i = 0; i < fins.count; ++i) {
            const double angle = fins.turn * kDegrees + 360.0 * i / fins.count;
            if (auto error = add(generators::MakeRocketFin(fins, radius, angle), fins.position); !error.empty()) {
                return error;
            }
        }
    }
    return {};
}

} // namespace

Out OutsideOf(const Rocket& rocket) {
    std::vector<kernel::Shape> solids;
    if (auto error = AddSolids(rocket.design, solids); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    for (const auto& side : rocket.design.sides) {
        std::vector<kernel::Shape> one;
        if (auto error = AddSolids(side.design, one); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        for (int i = 0; i < side.count; ++i) {
            const double angle = side.turn * kDegrees + 360.0 * i / side.count;
            for (const auto& solid : one) {
                const auto beside = kernel::TranslateShape(solid, {kPerMeter * side.distance, 0.0, -kPerMeter * side.position});
                const auto turned = beside ? kernel::RotateShape(beside.value, {{}, {0.0, 0.0, 1.0}}, angle) : beside;
                if (!turned) {
                    return turned;
                }
                solids.push_back(turned.value);
            }
        }
    }
    if (solids.empty()) {
        return Out::Failure("The rocket has no body yet");
    }
    const auto whole = kernel::UniteSolids(solids);
    return whole ? kernel::TranslateShape(whole.value, rocket.tip) : whole;
}

} // namespace spark3d::document
