#include "spark3d/simulation/compare.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace spark3d::simulation {

namespace {

bool HasShapes(const StudyResult& result) {
    return result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
}

} // namespace

std::vector<ComparedValue> Compare(const std::vector<const StudyResult*>& results) {
    std::vector<ComparedValue> rows;
    const auto add = [&](const std::string& title, const std::string& unit, const std::function<std::optional<double>(const StudyResult&)>& read) {
        ComparedValue row{title, unit, {}};
        for (const auto* result : results) {
            row.values.push_back(read(*result));
        }
        if (std::ranges::any_of(row.values, [](const auto& v) { return v.has_value(); })) {
            rows.push_back(std::move(row));
        }
    };
    add("Mass", "kg", [](const StudyResult& r) { return r.massKg > 0.0 ? std::optional(r.massKg) : std::nullopt; });

    struct Wanted {
        Quantity quantity;
        const char* title;
        bool low;
    };
    constexpr std::array kWanted{Wanted{Quantity::VonMises, "Highest von Mises stress", false},
                                 Wanted{Quantity::MaxPrincipal, "Highest tension", false},
                                 Wanted{Quantity::MinPrincipal, "Highest compression", true},
                                 Wanted{Quantity::Safety, "Lowest safety factor", true},
                                 Wanted{Quantity::FatigueReserve, "Lowest fatigue safety factor", true},
                                 Wanted{Quantity::LayerLoad, "Highest load between layers", false},
                                 Wanted{Quantity::Stretch, "Highest permanent stretch", false},
                                 Wanted{Quantity::Displacement, "Largest movement", false},
                                 Wanted{Quantity::Temperature, "Highest temperature", false},
                                 Wanted{Quantity::HeatFlux, "Highest heat flux", false}};
    for (const auto& wanted : kWanted) {
        add(wanted.title, UnitOf(wanted.quantity), [&wanted](const StudyResult& r) -> std::optional<double> {
            if (HasShapes(r) || r.steps.empty() || r.flow) {
                return std::nullopt;
            }
            const auto values = ValuesOf(r, 0, wanted.quantity);
            if (values.empty()) {
                return std::nullopt;
            }
            const auto range = RangeOf(values);
            return wanted.low ? range.low.value : range.high.value;
        });
    }
    add("Movement that stays", UnitOf(Quantity::Displacement), [](const StudyResult& r) -> std::optional<double> {
        if (!ShowsUnloaded(r.study) || r.steps.size() < 2) {
            return std::nullopt;
        }
        return RangeOf(ValuesOf(r, 1, Quantity::Displacement)).high.value;
    });
    add("Shortest life", "cycles", [](const StudyResult& r) { return r.fatigue ? std::optional(r.fatigue->shortest) : std::nullopt; });
    add("Highest force of the impact", "N", [](const StudyResult& r) { return r.impact ? std::optional(r.impact->force) : std::nullopt; });
    add("Time that the parts touch", "ms", [](const StudyResult& r) { return r.impact ? std::optional(r.impact->lastsMs) : std::nullopt; });
    for (const auto kind : {StudyKind::Vibration, StudyKind::Buckling}) {
        std::size_t most = 0;
        for (const auto* result : results) {
            most = std::max(most, result->study.kind == kind ? result->steps.size() : 0);
        }
        for (std::size_t i = 0; i < most; ++i) {
            const bool shakes = kind == StudyKind::Vibration;
            add((shakes ? "Natural frequency " : "Load factor ") + std::to_string(i + 1), shakes ? "Hz" : "", [kind, i](const StudyResult& r) {
                return r.study.kind == kind && i < r.steps.size() ? std::optional(r.steps[i].value) : std::nullopt;
            });
        }
    }
    return rows;
}

std::optional<double> ChangeInPercent(const ComparedValue& value) {
    if (value.values.size() != 2 || !value.values[0] || !value.values[1] || *value.values[0] == 0.0) {
        return std::nullopt;
    }
    if (value.unit == UnitOf(LoadKind::Temperature)) {
        return std::nullopt; // Its zero is not the lowest temperature.
    }
    const double first = *value.values[0];
    const double second = *value.values[1];
    // Compression is negative. More of it is more.
    return 100.0 * (first < 0.0 && second < 0.0 ? first - second : second - first) / std::abs(first);
}

} // namespace spark3d::simulation
