#include "mold_features.hpp"

#include "feature_support.hpp"
#include "route_features.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/mold_base.hpp"
#include "spark3d/kernel/ejector_pins.hpp"
#include "spark3d/kernel/mold_cavities.hpp"
#include "spark3d/kernel/mold_cooling.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace spark3d::document {

using namespace support;

namespace {

/// The direction that `kAxis` and `kFlipped` say.
Vec3 WayOf(const FeatureNode& f) {
    const int axis = GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z));
    const double way = GetInt(f, param::kFlipped, 0) != 0 ? -1.0 : 1.0;
    return {axis == static_cast<int>(StandardAxis::X) ? way : 0.0, axis == static_cast<int>(StandardAxis::Y) ? way : 0.0,
            axis == static_cast<int>(StandardAxis::Z) ? way : 0.0};
}

Outcome Split(const FeatureNode& f, const FeatureContext& context) {
    const BodyView part = context.findBody(f.targetBodyId);
    if (!part.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::MoldSpec spec;
    spec.pull = WayOf(f);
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
    kernel::CavityLayout layout;
    layout.columns = GetInt(f, param::kCountX, 1);
    layout.rows = GetInt(f, param::kCountY, 1);
    layout.columnGap = Get(f, param::kColumnGap, layout.columnGap);
    layout.rowGap = Get(f, param::kRowGap, layout.rowGap);
    layout.turned = GetInt(f, param::kTurned, 0) != 0;
    auto many = kernel::SplitMoldForMany(*part.shape, spec, sides, layout);
    if (!many) {
        return Fail(many.error);
    }
    auto mold = kernel::Result<kernel::SlideMold>::Success(std::move(many.value.mold));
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
        mold = kernel::CutRunner(mold.value, many.value.parts, spec.pull, runner);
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

/// A size in mm with up to one digit after the point.
std::string Trimmed(double value) {
    const long tenths = std::lround(value * 10.0);
    return std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(tenths % 10));
}

/// The sketch that says where bores or pins go, or null when they find their own places.
const FeatureNode* PlacesOf(const FeatureNode& f, const FeatureContext& context, std::string& error) {
    if (f.referenceFeatureId.empty()) {
        return nullptr;
    }
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    error = sketch ? std::string() : SketchMissing(f.referenceFeatureId);
    return sketch;
}

Outcome Cooling(const FeatureNode& f, const FeatureContext& context) {
    const BodyView piece = context.findBody(f.targetBodyId);
    if (!piece.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::CoolingSpec spec;
    spec.pull = WayOf(f);
    spec.diameter = Get(f, param::kDiameter, spec.diameter);
    spec.wall = Get(f, param::kWall, spec.wall);
    spec.count = GetInt(f, param::kCount, spec.count);
    const int along = GetInt(f, param::kAxis2, static_cast<int>(StandardAxis::X));
    spec.along = {along == static_cast<int>(StandardAxis::X) ? 1.0 : 0.0, along == static_cast<int>(StandardAxis::Y) ? 1.0 : 0.0,
                  along == static_cast<int>(StandardAxis::Z) ? 1.0 : 0.0};
    // The hole that is tapped for a pipe thread of ISO 228, and about how deep the fitting goes
    constexpr std::array<std::array<double, 2>, 5> kFittings{{{0.0, 0.0}, {8.8, 12.0}, {11.8, 15.0}, {15.25, 16.0}, {19.0, 20.0}}};
    const int fitting = GetInt(f, param::kFitting, 0);
    if (fitting < 0 || fitting >= static_cast<int>(kFittings.size())) {
        return Fail("Unknown fitting");
    }
    spec.fittingDiameter = kFittings[static_cast<std::size_t>(fitting)][0];
    spec.fittingDepth = kFittings[static_cast<std::size_t>(fitting)][1];
    std::string error;
    if (const auto* sketch = PlacesOf(f, context, error)) {
        for (const auto& curve : ProfileOf(*sketch->sketch)) {
            if (curve.kind != kernel::SketchCurveKind::Line) {
                return Fail("Bores are straight, so the sketch may only have lines");
            }
            spec.lines.emplace_back(InSpace(sketch->plane, curve.points.at(0)), InSpace(sketch->plane, curve.points.at(1)));
        }
        if (spec.lines.empty()) {
            return Fail("The sketch has no lines for the bores");
        }
    } else if (!error.empty()) {
        return Fail(error);
    }
    const auto bores = kernel::PlanCooling(*piece.shape, spec);
    if (!bores) {
        return Fail(bores.error);
    }
    kernel::TopologyHistory history;
    Shape removed;
    const auto drilled = KernelAdapter::MakeHoles(*piece.shape, kernel::CoolingHoles(bores.value, spec), &history, &removed);
    if (!drilled) {
        return Fail(drilled.error);
    }
    if (KernelAdapter::Validate(drilled.value).solidCount != 1) {
        return Fail("The bores would cut the piece apart");
    }
    FeatureOutcome outcome;
    outcome.shape = drilled.value;
    outcome.history = std::move(history);
    outcome.steps = {{kernel::BooleanOp::Cut, removed}};
    return Outcome::Success(std::move(outcome));
}

Outcome Ejectors(const FeatureNode& f, const FeatureContext& context) {
    const BodyView core = context.findBody(f.targetBodyId);
    if (!core.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::EjectorSpec spec;
    spec.pull = WayOf(f);
    spec.diameter = Get(f, param::kDiameter, spec.diameter);
    spec.behind = Get(f, param::kBehind, spec.behind);
    spec.guide = Get(f, param::kGuide, spec.guide);
    spec.clearance = Get(f, param::kClearance, spec.clearance);
    std::string error;
    if (const auto* sketch = PlacesOf(f, context, error)) {
        auto places = LoosePointsOf(*sketch->sketch);
        for (const auto& curve : ProfileOf(*sketch->sketch)) {
            if (curve.kind == kernel::SketchCurveKind::Circle) {
                places.push_back(curve.points.front());
            }
        }
        for (const auto& place : places) {
            spec.places.push_back(InSpace(sketch->plane, place));
        }
        if (places.empty()) {
            return Fail("The sketch has no points or circles that say where the pins go");
        }
    } else if (!error.empty()) {
        return Fail(error);
    } else {
        const BodyView cavity = context.findBody(f.toolBodyId);
        if (!cavity.shape) {
            return Fail(f.toolBodyId.empty() ? "Select the cavity half too, or a sketch with the places of the pins" : BodyMissing(f.toolBodyId));
        }
        const auto places = kernel::FindEjectorPlaces(*core.shape, *cavity.shape, spec, GetInt(f, param::kCount, 4));
        if (!places) {
            return Fail(places.error);
        }
        spec.places = places.value;
    }
    const auto pins = kernel::MakeEjectorPins(*core.shape, spec);
    if (!pins) {
        return Fail(pins.error);
    }
    kernel::TopologyHistory history;
    const auto drilled = KernelAdapter::MakeHoles(*core.shape, pins.value.holes, &history);
    if (!drilled) {
        return Fail(drilled.error);
    }
    FeatureOutcome outcome;
    for (std::size_t i = 0; i < pins.value.pins.size(); ++i) {
        const std::string name = "Ejector pin " + Trimmed(spec.diameter) + " x " + Trimmed(pins.value.lengths[i]);
        if (i == 0) {
            outcome.shape = pins.value.pins[i];
            outcome.bodyName = name;
        } else {
            outcome.others.push_back({f.outputBodyId + ".pin" + std::to_string(i + 1), name, pins.value.pins[i], std::nullopt});
        }
    }
    outcome.others.push_back({f.targetBodyId, {}, drilled.value, std::move(history)});
    return Outcome::Success(std::move(outcome));
}

Outcome Base(const FeatureNode& f, const FeatureContext& context) {
    const BodyView core = context.findBody(f.targetBodyId);
    if (!core.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const BodyView cavity = context.findBody(f.toolBodyId);
    if (!cavity.shape) {
        return Fail(f.toolBodyId.empty() ? "Select the cavity half too" : BodyMissing(f.toolBodyId));
    }
    generators::MoldBaseSpec spec;
    spec.pull = WayOf(f);
    spec.width = Get(f, param::kWidth, spec.width);
    spec.length = Get(f, param::kLength, spec.length);
    spec.turned = GetInt(f, param::kTurned, 0) != 0;
    spec.clampPlate = Get(f, param::kClampPlate, spec.clampPlate);
    spec.overhang = Get(f, param::kOverhang, spec.overhang);
    spec.supportPlate = Get(f, param::kSupportPlate, spec.supportPlate);
    spec.retainerPlate = Get(f, param::kRetainerPlate, spec.retainerPlate);
    spec.ejectorPlate = Get(f, param::kEjectorPlate, spec.ejectorPlate);
    spec.stroke = Get(f, param::kStroke, spec.stroke);
    spec.locatingRing = Get(f, param::kLocatingRing, spec.locatingRing);
    if (!f.referenceFeatureId.empty()) {
        const auto* pins = FindReference(f, context, FeatureType::EjectorPins);
        if (!pins) {
            return Fail("The ejector pins are gone: '" + f.referenceFeatureId + "'");
        }
        if (pins->targetBodyId != f.targetBodyId) {
            return Fail("The ejector pins belong to another core");
        }
        const kernel::EjectorSpec standard;
        std::string id = pins->outputBodyId;
        for (int i = 1; i <= kernel::kMostEjectors; id = pins->outputBodyId + ".pin" + std::to_string(++i)) {
            const BodyView pin = context.findBody(id);
            const auto box = pin.shape ? KernelAdapter::ComputeBoundingBox(*pin.shape) : kernel::Result<kernel::BoundingBox>::Failure("");
            if (box) {
                spec.pins.push_back({(box.value.min + box.value.max) * 0.5, Get(*pins, param::kDiameter, standard.diameter),
                                     Get(*pins, param::kBehind, standard.behind)});
            }
        }
    }
    auto base = generators::MakeMoldBase(*core.shape, *cavity.shape, spec);
    if (!base) {
        return Fail(base.error);
    }
    FeatureOutcome outcome;
    for (std::size_t i = 0; i < base.value.parts.size(); ++i) {
        auto& part = base.value.parts[i];
        if (i == 0) {
            outcome.shape = part.shape;
            outcome.bodyName = part.name;
        } else {
            outcome.others.push_back({f.outputBodyId + ".part" + std::to_string(i + 1), part.name, part.shape, std::nullopt});
        }
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace

Outcome EvaluateMold(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::MoldCooling: return Cooling(f, context);
    case FeatureType::EjectorPins: return Ejectors(f, context);
    case FeatureType::MoldBase: return Base(f, context);
    default: return Split(f, context);
    }
}

} // namespace spark3d::document
