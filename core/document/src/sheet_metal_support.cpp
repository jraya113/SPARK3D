#include "sheet_metal_support.hpp"

#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document::sheet {

double Get(const FeatureNode& f, const char* name, double fallback) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}
int GetInt(const FeatureNode& f, const char* name, int fallback) {
    return static_cast<int>(std::lround(Get(f, name, fallback)));
}

Outcome Fail(std::string message) {
    return Outcome::Failure(std::move(message));
}

Outcome ApplySteps(const Shape& body, std::vector<ToolStep> steps) {
    Shape current = body;
    std::optional<kernel::TopologyHistory> history;
    for (const auto& step : steps) {
        kernel::TopologyHistory now;
        const auto next = KernelAdapter::Boolean(current, step.tool, step.op, &now);
        if (!next) {
            return Fail(next.error);
        }
        history = history ? kernel::JoinHistories(*history, now) : std::move(now);
        current = next.value;
    }
    if (KernelAdapter::Validate(current).solidCount != 1) {
        return Fail("This would leave the sheet in several pieces");
    }
    FeatureOutcome outcome;
    outcome.shape = current;
    outcome.history = std::move(history);
    outcome.steps = std::move(steps);
    return Outcome::Success(std::move(outcome));
}

const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context) {
    const auto it = std::find_if(context.earlierFeatures.begin(), context.earlierFeatures.end(), [&](const auto& e) {
        return IsActive(e) && e.id == f.referenceFeatureId && e.type == FeatureType::Sketch && e.sketch;
    });
    return it == context.earlierFeatures.end() ? nullptr : &*it;
}

kernel::Vec3 InSpace(const kernel::Plane3& plane, const kernel::Vec2& p) {
    const auto& [o, n, x] = plane;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    return {o.x + x.x * p.u + y.x * p.v, o.y + x.y * p.u + y.y * p.v, o.z + x.z * p.u + y.z * p.v};
}

std::string BodyMissing(const FeatureNode& f) {
    return f.targetBodyId.empty() ? "Select a sheet metal part first" : "Body not found: '" + f.targetBodyId + "'";
}

std::string FaceMissing(const std::string& id) {
    return id.empty() ? "Select a face" : "Face not found: '" + id + "'";
}

kernel::Result<SheetMetalRule> RuleFor(const FeatureNode& f, const FeatureContext& context, const Shape& body) {
    using Out = kernel::Result<SheetMetalRule>;
    if (const auto known = FindSheetMetalRule(context.earlierFeatures, f.targetBodyId)) {
        return Out::Success(*known);
    }
    const auto thickness = SheetMetalEngine::SheetThickness(body);
    if (!thickness) {
        return Out::Failure(thickness.error);
    }
    const double t = thickness.value;
    return Out::Success({t, t, 0.44, t, 1.5 * t});
}

Outcome Edited(const kernel::Result<sheetmetal::SheetEdit>& edit) {
    if (!edit) {
        return Fail(edit.error);
    }
    FeatureOutcome outcome;
    outcome.shape = edit.value.shape;
    outcome.history = edit.value.history;
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document::sheet
