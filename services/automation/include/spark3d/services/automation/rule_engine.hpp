#pragma once

#include "spark3d/document/command_session.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::services::automation {

struct DesignRule {
    std::string name;
    std::string targetParameter;
    std::string expression; // ExprTk expression, e.g. "dx * 0.1"
};

struct DesignTableRow {
    std::string configName;
    std::map<std::string, double> parameterOverrides;
};

struct SweepPointResult {
    std::string configName;
    bool ok = false;
    double drivenValue = 0.0;
    double volumeMm3 = 0.0;
    double massKg = 0.0;
    double estimatedMaxStressMPa = 0.0;
    std::string error;
};

/// iLogic-style lightweight rule engine & design-table sweep runner backed by
/// SPARK3D's ExprTk ParameterTable and transactional ICommandSession.
/// Zero Qt dependencies.
class RuleEngine {
public:
    /// Adds or updates a rule mapping `targetParameter = expression`.
    void AddRule(const DesignRule& rule);
    [[nodiscard]] const std::vector<DesignRule>& Rules() const noexcept { return rules_; }

    /// Runs a parametric sweep over `rows` against `featureId` / `bodyId` inside
    /// `session`, recording updated volume, mass (using `densityKgM3`), and
    /// analytical/solver peak stress proxy at each point.
    [[nodiscard]] std::vector<SweepPointResult> RunDesignTableSweep(
        document::ICommandSession& session,
        const std::string& featureId,
        const std::string& bodyId,
        const std::string& primaryParam,
        const std::vector<DesignTableRow>& rows,
        double densityKgM3 = 2700.0,
        double referenceLoadN = 1000.0) const;

private:
    std::vector<DesignRule> rules_;
};

} // namespace spark3d::services::automation
