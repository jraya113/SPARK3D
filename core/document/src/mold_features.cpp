#include "mold_features.hpp"

#include "feature_support.hpp"
#include "spark3d/kernel/mold_split.hpp"

#include <utility>

namespace spark3d::document {

using namespace support;

Outcome EvaluateMold(const FeatureNode& f, const FeatureContext& context) {
    const BodyView part = context.findBody(f.targetBodyId);
    if (!part.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const int axis = GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z));
    const double way = GetInt(f, param::kFlipped, 0) != 0 ? -1.0 : 1.0;
    kernel::MoldSpec spec;
    spec.pull = {axis == static_cast<int>(StandardAxis::X) ? way : 0.0, axis == static_cast<int>(StandardAxis::Y) ? way : 0.0,
                 axis == static_cast<int>(StandardAxis::Z) ? way : 0.0};
    spec.sideMargin = Get(f, param::kSideMargin, spec.sideMargin);
    spec.cavityMargin = Get(f, param::kCavityMargin, spec.cavityMargin);
    spec.coreMargin = Get(f, param::kCoreMargin, spec.coreMargin);
    spec.shrinkage = Get(f, param::kShrinkage, 0.0);
    spec.wallsToCore = GetInt(f, param::kWallsToCore, 0) != 0;
    auto halves = kernel::SplitMold(*part.shape, spec);
    if (!halves) {
        return Fail(halves.error);
    }
    if (const double opening = Get(f, param::kOpening, 0.0); opening != 0.0) {
        if (opening < 0.0) {
            return Fail("The halves cannot be closer than closed");
        }
        const auto cavity = kernel::TranslateShape(halves.value.cavity, spec.pull * (0.5 * opening));
        const auto core = kernel::TranslateShape(halves.value.core, spec.pull * (-0.5 * opening));
        if (!cavity || !core) {
            return Fail(cavity ? core.error : cavity.error);
        }
        halves.value.cavity = cavity.value;
        halves.value.core = core.value;
    }
    FeatureOutcome outcome;
    outcome.shape = halves.value.cavity;
    outcome.bodyName = "Cavity";
    outcome.others.push_back({f.outputBodyId + ".core", "Core", halves.value.core, std::nullopt});
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document
