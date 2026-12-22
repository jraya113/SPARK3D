#include "mold_features.hpp"

#include "feature_support.hpp"
#include "route_features.hpp"
#include "spark3d/kernel/mold_slides.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <string>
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

    kernel::SlideSpec sides;
    sides.margin = Get(f, param::kSlideMargin, sides.margin);
    for (const auto& id : f.targetFaceIds) {
        const FaceRef* face = FindFace(part, id);
        if (!face) {
            return Fail(FaceMissing(id));
        }
        sides.faces.push_back(face->currentIndex);
    }
    auto mold = kernel::SplitMoldWithSlides(*part.shape, spec, sides);
    if (!mold) {
        return Fail(mold.error);
    }
    if (!f.referenceFeatureIds.empty()) {
        const auto lines = RouteLines(f, SourceOf(context));
        if (!lines) {
            return Fail(lines.error);
        }
        // The runner grows with the part, so it still ends on it.
        const double growth = 1.0 + spec.shrinkage / 100.0;
        kernel::RunnerSpec runner;
        for (const auto& line : lines.value) {
            if (line.arc) {
                return Fail("The runner can only follow straight lines");
            }
            runner.lines.emplace_back(line.from * growth, line.to * growth);
        }
        runner.diameter = Get(f, param::kRunnerDiameter, runner.diameter);
        runner.gateDiameter = Get(f, param::kGateDiameter, runner.gateDiameter);
        runner.gateLength = Get(f, param::kGateLength, runner.gateLength);
        runner.nozzle = Get(f, param::kNozzle, runner.nozzle);
        const auto grown = kernel::ScaleShape(*part.shape, {}, growth);
        mold = grown ? kernel::CutRunner(mold.value, grown.value, spec.pull, runner)
                     : kernel::Result<kernel::SlideMold>::Failure(grown.error);
        if (!mold) {
            return Fail(mold.error);
        }
    }

    auto& halves = mold.value.halves;
    if (const double opening = Get(f, param::kOpening, 0.0); opening != 0.0) {
        if (opening < 0.0) {
            return Fail("The halves cannot be closer than closed");
        }
        const auto move = [&](Shape& shape, const Vec3& way) {
            const auto moved = kernel::TranslateShape(shape, way);
            shape = moved ? moved.value : shape;
            return static_cast<bool>(moved);
        };
        bool all = move(halves.cavity, spec.pull * (0.5 * opening)) && move(halves.core, spec.pull * (-0.5 * opening));
        for (auto& slide : mold.value.slides) {
            all = all && move(slide.shape, slide.out * (0.5 * opening));
        }
        if (!all) {
            return Fail("The pieces of the mold could not be moved apart");
        }
    }
    FeatureOutcome outcome;
    outcome.shape = halves.cavity;
    outcome.bodyName = "Cavity";
    outcome.others.push_back({f.outputBodyId + ".core", "Core", halves.core, std::nullopt});
    for (std::size_t i = 0; i < mold.value.slides.size(); ++i) {
        const std::string number = std::to_string(i + 1);
        outcome.others.push_back({f.outputBodyId + ".slide" + number, "Slide " + number, mold.value.slides[i].shape, std::nullopt});
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document
