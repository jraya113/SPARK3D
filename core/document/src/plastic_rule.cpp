#include "spark3d/document/plastic_rule.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace spark3d::document {

namespace {

struct Field {
    const char* name;
    double PlasticRule::*value;
};
constexpr std::array kFields{
    Field{kPlasticWall, &PlasticRule::wall},       Field{kPlasticDraft, &PlasticRule::draftDegrees},
    Field{kPlasticRadius, &PlasticRule::radius},   Field{kPlasticLeast, &PlasticRule::leastWall},
    Field{kPlasticMost, &PlasticRule::mostWall},   Field{kPlasticScrew, &PlasticRule::screwHole}};

// Wall thicknesses: the design guidelines of Protolabs for injection molding. Screw holes: the guide of
// TR Fastenings for 30 degree thread-forming screws. Both read in December 2026.
constexpr std::array kPlastics{
    Plastic{"ABS", 1.143, 3.556, 0.80},
    Plastic{"Acrylic (PMMA)", 0.635, 12.7, 0.85},
    Plastic{"Acetal (POM)", 0.762, 3.048, 0.75},
    Plastic{"Nylon (PA 6)", 0.762, 2.921, 0.75},
    Plastic{"Polycarbonate (PC)", 1.016, 3.81, 0.85},
    Plastic{"Polyethylene (HDPE)", 0.762, 5.08, 0.75},
    Plastic{"Polypropylene (PP)", 0.889, 3.81, 0.75},
    Plastic{"Polystyrene (PS)", 0.889, 3.81, 0.80},
};

std::string Text(double value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(10) << value;
    return text.str();
}

} // namespace

std::span<const Plastic> Plastics() {
    return kPlastics;
}

std::optional<PlasticRule> FindPlasticRule(const std::vector<GlobalParameter>& parameters) {
    PlasticRule rule;
    bool found = false;
    for (const auto& field : kFields) {
        const auto it = std::find_if(parameters.begin(), parameters.end(),
                                     [&](const auto& p) { return p.name == field.name && p.valid; });
        if (it != parameters.end()) {
            rule.*field.value = it->value;
            found = found || field.name == kFields.front().name;
        }
    }
    return found ? std::optional(rule) : std::nullopt;
}

std::vector<ParameterInput> PlasticParameters(const PlasticRule& rule, const std::optional<PlasticRule>& now) {
    std::vector<ParameterInput> inputs;
    for (const auto& field : kFields) {
        if (!now || std::abs(rule.*field.value - (*now).*field.value) > 1.0e-9) {
            inputs.push_back({field.name, Text(rule.*field.value)});
        }
    }
    return inputs;
}

} // namespace spark3d::document
