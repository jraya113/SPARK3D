#pragma once

#include "sheet_metal_features.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <string>
#include <vector>

// What the features of sheet metal share.
namespace spark3d::document::sheet {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using sheetmetal::SheetMetalEngine;
using sheetmetal::SheetMetalRule;
using Outcome = kernel::Result<FeatureOutcome>;

[[nodiscard]] double Get(const FeatureNode& f, const char* name, double fallback);
[[nodiscard]] int GetInt(const FeatureNode& f, const char* name, int fallback);
[[nodiscard]] Outcome Fail(std::string message);
/// Applies steps to a body one after the other and keeps track of its faces.
[[nodiscard]] Outcome ApplySteps(const Shape& body, std::vector<ToolStep> steps);

/// The sketch that the feature uses, or null.
[[nodiscard]] const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context);

[[nodiscard]] kernel::Vec3 InSpace(const kernel::Plane3& plane, const kernel::Vec2& p);

inline constexpr char kNoSketch[] = "Select a sketch";

[[nodiscard]] std::string BodyMissing(const FeatureNode& f);

/// The current index of a face or an edge of the body, -1 when it is gone.
template <typename Ref>
int IndexOf(const std::vector<Ref>& refs, const std::string& id) {
    const auto it = std::find_if(refs.begin(), refs.end(), [&](const Ref& ref) { return ref.id == id; });
    return it == refs.end() ? -1 : it->currentIndex;
}

[[nodiscard]] std::string FaceMissing(const std::string& id);
/// The values of the sheet, measured when the body was not made as one.
[[nodiscard]] kernel::Result<SheetMetalRule> RuleFor(const FeatureNode& f, const FeatureContext& context, const Shape& body);

[[nodiscard]] Outcome Edited(const kernel::Result<sheetmetal::SheetEdit>& edit);

// One function for each kind of feature
[[nodiscard]] Outcome EdgeFold(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Contour(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Fold(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Rip(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Corner(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Join(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Cut(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Convert(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Roll(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Loft(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Punch(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Side(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Mark(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Unfold(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Refold(const FeatureNode& f, const FeatureContext& context);

} // namespace spark3d::document::sheet
