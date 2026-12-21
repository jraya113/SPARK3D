#include "spark3d/services/automation/rule_engine.hpp"

#include "spark3d/document/parameter_table.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::services::automation {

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

        bool anyFailed = false;
        std::string lastErr;
        for (const auto& p : table.List()) {
            const auto setRes = session.SetParameter(featureId, p.name, p.value);
            if (!setRes.ok) {
                anyFailed = true;
                lastErr = setRes.error;
                break;
            }
            if (p.name == primaryParam) {
                pt.drivenValue = p.value;
            }
        }
        if (anyFailed) {
            pt.ok = false;
            pt.error = lastErr;
            results.push_back(std::move(pt));
            continue;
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
