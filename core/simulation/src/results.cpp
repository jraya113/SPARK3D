#include "spark3d/simulation/results.hpp"

#include "vec.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <string_view>

namespace spark3d::simulation {

namespace {

/// The number in a field of fixed width. CalculiX leaves no space between numbers.
double NumberAt(std::string_view line, std::size_t start, std::size_t width) {
    if (start >= line.size()) {
        return 0.0;
    }
    std::string_view field = line.substr(start, width);
    const auto first = field.find_first_not_of(" +");
    if (first == std::string_view::npos) {
        return 0.0;
    }
    field.remove_prefix(first);
    double value = 0.0;
    const auto read = std::from_chars(field.data(), field.data() + field.size(), value);
    return read.ec == std::errc{} ? value : std::numeric_limits<double>::quiet_NaN();
}

/// Reads the values of a node, which have no gaps between them when they are negative. The Windows
/// program writes three digits in the exponent and moves the columns, so go by the digits.
std::array<double, 6> ValuesAt(std::string_view line, std::size_t start) {
    std::array<double, 6> values{};
    std::size_t at = start;
    for (double& value : values) {
        while (at < line.size() && (line[at] == ' ' || line[at] == '\r')) {
            ++at;
        }
        if (at >= line.size()) {
            break;
        }
        const auto exponent = line.find('E', at);
        if (exponent == std::string_view::npos) {
            value = std::numeric_limits<double>::quiet_NaN(); // Written as NaN or Inf
            break;
        }
        std::size_t end = exponent + 2; // After the sign
        while (end < line.size() && end < exponent + 5 && line[end] >= '0' && line[end] <= '9') {
            ++end;
        }
        value = NumberAt(line, at, end - at);
        at = end;
    }
    return values;
}

enum class Field { None, Displacement, Stress, Stretch, Force, Temperature, HeatFlux };

Field FieldOf(std::string_view header) {
    const auto name = header.substr(std::min<std::size_t>(5, header.size()), 8);
    if (name.starts_with("DISP")) return Field::Displacement;
    if (name.starts_with("STRESS")) return Field::Stress;
    if (name.starts_with("PE")) return Field::Stretch;
    if (name.starts_with("FORC")) return Field::Force;
    if (name.starts_with("NDTEMP")) return Field::Temperature;
    if (name.starts_with("FLUX")) return Field::HeatFlux;
    return Field::None;
}

} // namespace

kernel::Result<std::vector<ResultStep>> ReadFrd(const std::filesystem::path& file, std::size_t nodeCount) {
    using Out = kernel::Result<std::vector<ResultStep>>;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Out::Failure("CalculiX wrote no results");
    }
    std::vector<ResultStep> steps;
    std::string lastSet;
    Field field = Field::None;
    double worst = 0.0;
    std::string line;
    while (std::getline(in, line)) {
        const std::string_view text = line;
        if (text.starts_with("  100C")) {
            field = Field::None;
            if (const auto set = line.substr(6, 6); steps.empty() || set != lastSet) {
                lastSet = set;
                steps.emplace_back();
                steps.back().value = NumberAt(text, 12, 12);
            }
        } else if (text.starts_with(" -4") && !steps.empty()) {
            field = FieldOf(text);
            auto& step = steps.back();
            switch (field) {
            case Field::Displacement: step.displacement.resize(nodeCount); break;
            case Field::Stress: step.stress.resize(nodeCount); break;
            case Field::Stretch: step.stretch.resize(nodeCount); break;
            case Field::Force: step.force.resize(nodeCount); break;
            case Field::Temperature: step.temperature.resize(nodeCount); break;
            case Field::HeatFlux: step.heatFlux.resize(nodeCount); break;
            case Field::None: break;
            }
        } else if (text.starts_with(" -3")) {
            field = Field::None;
        } else if (field != Field::None && text.starts_with(" -1")) {
            const double number = NumberAt(text, 3, 10);
            if (!(number >= 1.0) || number > static_cast<double>(nodeCount)) {
                continue; // A helper node that is not part of the body
            }
            const auto n = static_cast<std::size_t>(number) - 1;
            const auto v = ValuesAt(text, 13);
            for (const double value : v) {
                worst += std::abs(value); // Becomes NaN or infinite when one value is.
            }
            auto& step = steps.back();
            switch (field) {
            case Field::Displacement: step.displacement[n] = {v[0], v[1], v[2]}; break;
            case Field::Stress: step.stress[n] = v; break;
            case Field::Stretch: step.stretch[n] = v[0]; break;
            case Field::Force: step.force[n] = {v[0], v[1], v[2]}; break;
            case Field::Temperature: step.temperature[n] = v[0]; break;
            case Field::HeatFlux: step.heatFlux[n] = Times({v[0], v[1], v[2]}, 1000.0); break; // From mW/mm2
            case Field::None: break;
            }
        }
    }
    if (steps.empty()) {
        return Out::Failure("CalculiX wrote no results");
    }
    if (!std::isfinite(worst)) {
        return Out::Failure("The results are not numbers. Check that the supports hold the part");
    }
    return Out::Success(std::move(steps));
}

double VonMises(const Stress& s) {
    const double a = s[0] - s[1];
    const double b = s[1] - s[2];
    const double c = s[2] - s[0];
    return std::sqrt(0.5 * (a * a + b * b + c * c) + 3.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
}

std::array<double, 3> PrincipalStresses(const Stress& s) {
    const Matrix<3> m{{{s[0], s[3], s[5]}, {s[3], s[1], s[4]}, {s[5], s[4], s[2]}}};
    const auto e = EigenOf(m);
    return {e.values[2], e.values[1], e.values[0]};
}

const char* TitleOf(Quantity quantity) {
    switch (quantity) {
    case Quantity::VonMises: return "Von Mises stress";
    case Quantity::MaxPrincipal: return "Highest tension";
    case Quantity::MinPrincipal: return "Highest compression";
    case Quantity::Displacement: return "Displacement";
    case Quantity::DisplacementX: return "X displacement";
    case Quantity::DisplacementY: return "Y displacement";
    case Quantity::DisplacementZ: return "Z displacement";
    case Quantity::Safety: return "Safety factor";
    case Quantity::Stretch: return "Permanent stretch";
    case Quantity::LayerLoad: return "Load between layers";
    case Quantity::Temperature: return "Temperature";
    case Quantity::HeatFlux: return "Heat flux";
    case Quantity::FlowSpeed: return "Speed";
    case Quantity::FlowPressure: return "Pressure";
    case Quantity::AirTemperature: return "Air temperature";
    case Quantity::Life: return "Life (powers of ten)";
    case Quantity::FatigueReserve: return "Fatigue safety factor";
    }
    return "";
}

const char* UnitOf(Quantity quantity) {
    switch (quantity) {
    case Quantity::VonMises:
    case Quantity::MaxPrincipal:
    case Quantity::MinPrincipal: return "MPa";
    case Quantity::Displacement:
    case Quantity::DisplacementX:
    case Quantity::DisplacementY:
    case Quantity::DisplacementZ: return "mm";
    case Quantity::Safety:
    case Quantity::Life:
    case Quantity::FatigueReserve: return "";
    case Quantity::Stretch:
    case Quantity::LayerLoad: return "%";
    case Quantity::Temperature:
    case Quantity::AirTemperature: return "\u00B0C";
    case Quantity::HeatFlux: return "W/m\u00B2";
    case Quantity::FlowSpeed: return "m/s";
    case Quantity::FlowPressure: return "Pa";
    }
    return "";
}

std::vector<Quantity> QuantitiesOf(const StudyResult& result, std::size_t step) {
    std::vector<Quantity> out;
    if (step >= result.steps.size()) {
        return out;
    }
    if (result.flow) {
        return {Quantity::FlowSpeed, Quantity::FlowPressure};
    }
    if (result.cooling) {
        return {Quantity::Temperature, Quantity::AirTemperature, Quantity::FlowSpeed};
    }
    const auto& s = result.steps[step];
    if (result.fatigue) {
        out = {Quantity::FatigueReserve, Quantity::Life};
    }
    if (!s.stress.empty()) {
        out.push_back(Quantity::VonMises);
        bool known = result.study.material.yieldMPa > 0.0;
        for (std::size_t part = 1; part < result.parts.size(); ++part) {
            known = known || MaterialOf(result.study, part).yieldMPa > 0.0;
        }
        if (known) {
            out.push_back(Quantity::Safety);
            if (!s.layerUse.empty()) {
                out.push_back(Quantity::LayerLoad);
            }
        }
        if (!s.stretch.empty()) {
            out.push_back(Quantity::Stretch);
        }
        out.insert(out.end(), {Quantity::MaxPrincipal, Quantity::MinPrincipal});
    }
    if (result.warp) {
        out.insert(out.begin(), Quantity::Displacement);
        out.insert(out.end(), {Quantity::DisplacementX, Quantity::DisplacementY, Quantity::DisplacementZ});
    } else if (!s.displacement.empty()) {
        out.push_back(Quantity::Displacement);
        if (!s.stress.empty()) {
            out.insert(out.end(), {Quantity::DisplacementX, Quantity::DisplacementY, Quantity::DisplacementZ});
        }
    }
    if (!s.temperature.empty()) {
        out.push_back(Quantity::Temperature);
    }
    if (!s.heatFlux.empty()) {
        out.push_back(Quantity::HeatFlux);
    }
    return out;
}

std::vector<double> ValuesOf(const StudyResult& result, std::size_t step, Quantity quantity) {
    std::vector<double> out;
    if (step >= result.steps.size()) {
        return out;
    }
    const auto& s = result.steps[step];
    const auto collect = [&out](const auto& field, const auto& value) {
        out.reserve(field.size());
        for (const auto& entry : field) {
            out.push_back(value(entry));
        }
    };
    switch (quantity) {
    case Quantity::VonMises: collect(s.stress, VonMises); break;
    case Quantity::MaxPrincipal: collect(s.stress, [](const Stress& v) { return PrincipalStresses(v)[0]; }); break;
    case Quantity::MinPrincipal: collect(s.stress, [](const Stress& v) { return PrincipalStresses(v)[2]; }); break;
    case Quantity::Stretch: collect(s.stretch, [](double v) { return 100.0 * std::max(v, 0.0); }); break;
    case Quantity::LayerLoad: collect(s.layerUse, [](double v) { return 100.0 * v; }); break;
    case Quantity::Safety:
        if (!s.use.empty()) {
            for (std::size_t n = 0; n < s.use.size(); ++n) {
                out.push_back(std::min(kMaxSafety, 1.0 / std::max({s.use[n], s.layerUse[n], 1.0e-30})));
            }
            break;
        }
        for (std::size_t n = 0, part = 0; n < s.stress.size(); ++n) {
            while (part + 1 < result.parts.size() && n >= result.parts[part].nodes.end) {
                ++part;
            }
            // A part of unknown strength does not say anything about the safety.
            const double yield = part == 0 ? result.study.material.yieldMPa : MaterialOf(result.study, part).yieldMPa;
            out.push_back(yield > 0.0 ? std::min(kMaxSafety, yield / std::max(VonMises(s.stress[n]), 1.0e-30)) : kMaxSafety);
        }
        break;
    case Quantity::Displacement: collect(s.displacement, Length); break;
    case Quantity::DisplacementX: collect(s.displacement, [](const Vec3& v) { return v.x; }); break;
    case Quantity::DisplacementY: collect(s.displacement, [](const Vec3& v) { return v.y; }); break;
    case Quantity::DisplacementZ: collect(s.displacement, [](const Vec3& v) { return v.z; }); break;
    case Quantity::Temperature: out = s.temperature; break;
    case Quantity::HeatFlux: collect(s.heatFlux, Length); break;
    case Quantity::FlowSpeed:
        if (result.flow) {
            collect(result.flow->velocity, Length);
        }
        break;
    case Quantity::FlowPressure:
        if (result.flow) {
            out = result.flow->pressure;
        }
        break;
    case Quantity::Life:
        if (result.fatigue) {
            collect(result.fatigue->cycles, [](double v) { return std::log10(std::max(v, 1.0)); });
        }
        break;
    case Quantity::FatigueReserve:
        if (result.fatigue) {
            out = result.fatigue->reserve;
        }
        break;
    case Quantity::AirTemperature: break; // Not at nodes. SliceAir and AirLines show it
    }
    return out;
}

Range RangeOf(const std::vector<double>& values) {
    if (values.empty()) {
        return {};
    }
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    return {{*low, static_cast<int>(low - values.begin())}, {*high, static_cast<int>(high - values.begin())}};
}

std::optional<Drag> DragOf(const StudyResult& result) {
    const auto& loads = result.study.loads;
    const auto wind = std::find_if(loads.begin(), loads.end(), [](const Load& l) { return l.kind == LoadKind::Wind; });
    if (!result.flow || wind == loads.end() || !(result.flow->referenceArea > 0.0) || wind->magnitude == 0.0) {
        return std::nullopt;
    }
    const auto& totals = result.flow->totals;
    const Vec3 along = Times(Unit(wind->direction), wind->magnitude < 0.0 ? -1.0 : 1.0);
    const double force = Dot(Plus(totals.pressureForce, totals.frictionForce), along);
    const double pressure = 0.5 * result.study.fluid.densityKgM3 * wind->magnitude * wind->magnitude;
    return Drag{force, force / (pressure * result.flow->referenceArea * 1.0e-6)};
}

double SuggestedScale(const StudyResult& result, std::size_t step) {
    if (step >= result.steps.size() || result.steps[step].displacement.empty() || result.mesh.nodes.empty()) {
        return 1.0;
    }
    Vec3 low = result.mesh.nodes.front();
    Vec3 high = low;
    for (const auto& p : result.mesh.nodes) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    double largest = 0.0;
    for (const auto& u : result.steps[step].displacement) {
        largest = std::max(largest, Length(u));
    }
    return largest > 0.0 ? 0.07 * Length(Minus(high, low)) / largest : 1.0;
}

} // namespace spark3d::simulation
