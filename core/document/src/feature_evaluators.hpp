#pragma once

// Private to core/document: what makes each feature. EvaluateShapeOperation calls these.

#include "feature_support.hpp"
#include "spark3d/document/component.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::document::evaluate {

using namespace support;

// hole_features.cpp
[[nodiscard]] Outcome Hole(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Thread(const FeatureNode& f, const FeatureContext& context);

// pattern_features.cpp
[[nodiscard]] Outcome PatternRectangular(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome PatternCircular(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Mirror(const FeatureNode& f, const FeatureContext& context);
/// A copy at every loose point of a sketch. The first point stands for the original.
[[nodiscard]] Outcome PatternSketch(const FeatureNode& f, const FeatureContext& context);
/// Copies along the line of a sketch. The start of the line stands for the original.
[[nodiscard]] Outcome PatternPath(const FeatureNode& f, const FeatureContext& context);
/// Copies of a placed part at every place of a pattern that another placed part has inside.
[[nodiscard]] Outcome PatternFollow(const FeatureNode& f, const FeatureContext& context);

// extrude_features.cpp
[[nodiscard]] Outcome ExtrudeSketch(const FeatureNode& f, const FeatureContext& context);
/// The sketch goes through all of the bodies, or as deep as kDistance says when that is not 0. A body that it
/// does not meet stays as it is.
[[nodiscard]] Outcome CutParts(const FeatureNode& f, const FeatureContext& context);

// profile_features.cpp
[[nodiscard]] Outcome Rib(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Sweep(const FeatureNode& f);
[[nodiscard]] Outcome SweepSketch(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome LoftSketch(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome RibSketch(const FeatureNode& f, const FeatureContext& context);
/// Turns or winds the profile of a sketch around an axis of the same sketch.
[[nodiscard]] Outcome TurnSketch(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Emboss(const FeatureNode& f, const FeatureContext& context);

// body_features.cpp
[[nodiscard]] Outcome CombineBodies(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome SplitBody(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Draft(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome SplitFace(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome MoveWholeBody(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome ScaleBody(const FeatureNode& f, const FeatureContext& context);

// constraint_features.cpp
[[nodiscard]] Outcome Fastener(const FeatureNode& f, const FeatureContext& context);
/// Moves the target body once, so that the centers of two faces meet.
[[nodiscard]] Outcome AlignBody(const FeatureNode& f, const FeatureContext& context);
/// Moves f.targetBodyId so that its face meets the face on f.toolBodyId, which stays in place.
[[nodiscard]] Outcome Constrain(const FeatureNode& f, const FeatureContext& context);

// patch_features.cpp
/// Covers a whole face. Without one, the feature names the edges.
[[nodiscard]] Outcome Patch(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome LoftSurface(const FeatureNode& f);
[[nodiscard]] Outcome Extend(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Stitch(const FeatureNode& f, const FeatureContext& context);

// component_features.cpp
[[nodiscard]] Outcome Imported(const FeatureNode& f);
[[nodiscard]] Outcome MakeForm(const FeatureNode& f);
[[nodiscard]] Outcome Place(const FeatureNode& f, const FeatureContext& context);
[[nodiscard]] Outcome Derive(const FeatureNode& f);
[[nodiscard]] Outcome CheckDerivedParameters(const FeatureNode& f);

/// The item of the file that a derived feature takes, or why it is not there.
template <typename Item>
[[nodiscard]] kernel::Result<const Item*> FindSource(const FeatureNode& f, const std::vector<Item> ComponentPart::* items, const char* what) {
    using Out = kernel::Result<const Item*>;
    if (!f.component) {
        return Out::Failure("It is not known which file this comes from");
    }
    const auto& all = (*f.component).*items;
    const auto found = std::find_if(all.begin(), all.end(), [&](const Item& item) { return item.id == f.sourceId; });
    if (found != all.end()) {
        return Out::Success(&*found);
    }
    return Out::Failure(IsUsable(*f.component) ? f.component->name + " no longer has this " + what : f.component->error);
}

[[nodiscard]] inline const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context) {
    return FindReference(f, context, FeatureType::Sketch);
}

[[nodiscard]] inline bool MakesSurface(const FeatureNode& f) {
    return GetInt(f, param::kSurface, 0) != 0;
}

} // namespace spark3d::document::evaluate
