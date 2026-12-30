#include "spark3d/services/automation/rule_engine.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/parameter_table.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::services::automation {

namespace {

/// Gives a feature these values in one step, so that the model is computed only once.
document::CommandResult SetValues(document::ICommandSession& session, const std::string& featureId,
                                  const std::vector<document::GlobalParameter>& values) {
    auto feature = session.GetFeature(featureId);
    // The thickness of a sheet changes other values of the feature, which only SetParameter does.
    const bool oneByOne = !feature || std::any_of(values.begin(), values.end(), [](const auto& value) {
        return value.name == document::param::kThickness;
    });
    if (oneByOne) {
        for (const auto& value : values) {
            if (auto done = session.SetParameter(featureId, value.name, value.value); !done.ok) {
                return done;
            }
        }
        return document::CommandResult::Success("SetValues");
    }
    for (const auto& value : values) {
        feature->parameters[value.name] = value.value;
        feature->formulas.erase(value.name);
    }
    return session.UpdateFeature(*feature);
}

} // namespace

void RuleEngine::AddRule(const DesignRule& rule) {
    for (auto& r : rules_) {
        if (r.name == rule.name) {
            r = rule;
            return;
        }
    }
    rules_.push_back(rule);
}

std::vector<SweepPointResult> RuleEngine::RunDesignTableSweep(
    document::ICommandSession& session,
    const std::string& featureId,
    const std::string& bodyId,
    const std::string& primaryParam,
    const std::vector<DesignTableRow>& rows,
    double densityKgM3,
    double referenceLoadN) const {
    std::vector<SweepPointResult> results;
    results.reserve(rows.size());

    for (const auto& row : rows) {
        SweepPointResult pt;
        pt.configName = row.configName;

        document::ParameterTable table;
        for (const auto& [k, v] : row.parameterOverrides) {
            (void)table.SetExpression(k, std::to_string(v));
        }
        for (const auto& rule : rules_) {
            (void)table.SetExpression(rule.targetParameter, rule.expression);
        }
        std::string evalErr;
        if (!table.EvaluateAll(&evalErr)) {
            pt.ok = false;
            pt.error = evalErr;
            results.push_back(std::move(pt));
            continue;
        }

        const auto values = table.List();
        if (const auto done = SetValues(session, featureId, values); !done.ok) {
            pt.ok = false;
            pt.error = done.error;
            results.push_back(std::move(pt));
            continue;
        }
        for (const auto& value : values) {
            if (value.name == primaryParam) {
                pt.drivenValue = value.value;
            }
        }

        // Read updated geometry metrics from ICommandSession.
        for (const auto& b : session.ListBodies()) {
            if (b.id == bodyId || bodyId.empty()) {
                pt.volumeMm3 = b.volume;
                pt.massKg = b.volume * 1.0e-9 * densityKgM3;
                const double dx = std::max(1.0e-3, b.bounds.max.x - b.bounds.min.x);
                const double dy = std::max(1.0e-3, b.bounds.max.y - b.bounds.min.y);
                const double dz = std::max(1.0e-3, b.bounds.max.z - b.bounds.min.z);
                // Cantilever bending stress proxy: sigma = 6*F*L / (b*h^2) in MPa (N/mm^2).
                pt.estimatedMaxStressMPa = (6.0 * referenceLoadN * dx) / (dy * dz * dz);
                pt.ok = true;
                break;
            }
        }
        if (!pt.ok) {
            pt.error = "Target body not found after rule rebuild: " + bodyId;
        }
        results.push_back(std::move(pt));
    }
    return results;
}

} // namespace spark3d::services::automation
