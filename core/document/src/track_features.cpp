#include "generated_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

using namespace support;

namespace {

std::string Short(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.4g", value);
    return buffer;
}

} // namespace

generators::TrackSpec TrackOf(const FeatureNode& f) {
    generators::TrackSpec s;
    s.pitch = Get(f, param::kPitch, s.pitch);
    s.teeth = GetInt(f, param::kTeeth, s.teeth);
    s.matingTeeth = GetInt(f, param::kTeeth2, s.matingTeeth);
    s.centerDistance = Get(f, param::kDistance, s.centerDistance);
    s.width = Get(f, param::kWidth, s.width);
    s.thickness = Get(f, param::kThickness, s.thickness);
    s.pin = Get(f, param::kDiameter, s.pin);
    s.play = Get(f, param::kClearance, s.play);
    s.window = Get(f, param::kOpening, s.window);
    s.pad = static_cast<generators::TrackPad>(GetInt(f, param::kKind, static_cast<int>(s.pad)));
    s.padHeight = Get(f, param::kHeight, s.padHeight);
    return s;
}

std::vector<Shape> MakeTrackAhead(const FeatureNode& f) {
    const auto spec = TrackOf(f);
    const int made = GetInt(f, param::kMake, 0);
    std::vector<kernel::Result<Shape>> parts;
    if (made == static_cast<int>(TrackParts::Everything) || made == static_cast<int>(TrackParts::WithoutTrack)) {
        parts.push_back(generators::MakeTrackWheel(spec, false, HubOf(f, false)));
        parts.push_back(generators::MakeTrackWheel(spec, true, HubOf(f, true)));
    }
    if (made == static_cast<int>(TrackParts::Everything) || made == static_cast<int>(TrackParts::OnlyTrack)) {
        parts.push_back(generators::MakeTrack(spec));
    }
    std::vector<Shape> shapes;
    for (const auto& part : parts) {
        if (part) { // The shape remembers what is measured here.
            static_cast<void>(kernel::KernelAdapter::EnumerateFaces(part.value));
            static_cast<void>(kernel::KernelAdapter::EnumerateEdges(part.value));
            static_cast<void>(kernel::KernelAdapter::ComputeVolume(part.value));
            static_cast<void>(kernel::KernelAdapter::Validate(part.value));
            shapes.push_back(part.value);
        }
    }
    return shapes;
}

Outcome EvaluateTrack(const FeatureNode& f, const FeatureContext& context) {
    const auto spec = TrackOf(f);
    const int made = GetInt(f, param::kMake, 0);
    if (spec.pad < generators::TrackPad::None || spec.pad > generators::TrackPad::Chevron || made < 0 ||
        made > static_cast<int>(TrackParts::OnlyLink)) {
        return Fail("Unknown kind of track");
    }
    const auto parts = static_cast<TrackParts>(made);
    const auto frame = StandingFrameOf(f, context);
    if (!frame) {
        return Fail(frame.error);
    }
    FeatureOutcome outcome;
    std::string error;
    // The first one is the body of the feature, the others stand beside it.
    const auto add = [&](const char* suffix, std::string name, const kernel::Result<Shape>& part) {
        const auto placed = part && error.empty() ? kernel::PlaceCopy(part.value, frame.value) : part;
        if (!placed) {
            error = error.empty() ? placed.error : error;
        } else if (outcome.shape.IsNull()) {
            outcome.shape = placed.value;
            outcome.bodyName = std::move(name);
        } else {
            outcome.others.push_back({f.outputBodyId + suffix, std::move(name), placed.value, {}});
        }
    };
    const std::string size = Short(spec.pitch) + " x " + Short(spec.width);
    if (parts == TrackParts::OnlyLink) {
        add("", "Track link " + size, generators::MakeTrackLink(spec));
        add(".pin", "Track pin " + Short(spec.pin) + " x " + Short(spec.width), generators::MakeTrackPin(spec));
        return error.empty() ? Outcome::Success(std::move(outcome)) : Fail(error);
    }
    const auto facts = generators::DescribeTrack(spec);
    if (!facts) {
        return Fail(facts.error);
    }
    if (parts != TrackParts::OnlyTrack) {
        for (const bool second : {false, true}) {
            add(".mate", "Track wheel, " + std::to_string(second ? spec.matingTeeth : spec.teeth) + " teeth",
                generators::MakeTrackWheel(spec, second, HubOf(f, second)));
        }
    }
    if (parts != TrackParts::WithoutTrack) {
        add(".track", "Track " + size + ", " + std::to_string(facts.value.links) + " links", generators::MakeTrack(spec));
    }
    return error.empty() ? Outcome::Success(std::move(outcome)) : Fail(error);
}

} // namespace spark3d::document
