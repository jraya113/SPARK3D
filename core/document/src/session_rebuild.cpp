#include "document_session_impl.hpp"

#include "feature_operations.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

const FeatureNode* DocumentSession::Impl::ComponentWith(std::string_view bodyId) const {
    const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::Component && f.outputBodyId == bodyId;
    });
    return found == features.end() ? nullptr : &*found;
}

AssemblyModel DocumentSession::Impl::ModelOf(const std::vector<FeatureNode>& features,
                                           const std::vector<BodyRecord>& bodies) {
    return AssemblyModel(features, [&](std::string_view id) {
        const auto found = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; });
        return found == bodies.end() ? BodyView{} : BodyView{&found->shape, &found->faces.Get(), &found->edges.Get()};
    });
}

bool DocumentSession::Impl::SolveConstraints(const std::vector<BodyRecord>& modeled) {
    constraintErrors.clear();
    if (std::none_of(features.begin(), features.end(),
                     [](const auto& f) { return f.type == FeatureType::Constraint; })) {
        return false;
    }
    AssemblyModel model = ModelOf(features, modeled);
    model.Solve();
    constraintErrors = model.Errors();
    for (auto& f : features) {
        // A new link keeps the joints as they stand to each other now.
        if (IsLinkOfJoints(f) && IsActive(f) && !f.parameters.contains(param::kAngleDeg) && !constraintErrors.contains(f.id)) {
            f.parameters[param::kAngleDeg] = model.PhaseOf(f.id).value_or(0.0);
        }
        if (const auto frames = model.NewFrames().find(f.id); frames != model.NewFrames().end() && !constraintErrors.contains(f.id)) {
            f.frames = frames->second;
        }
    }
    const auto moved = model.Moved();
    for (const auto& part : moved) {
        FindFeature(part.featureId)->plane = part.place;
    }
    return !moved.empty();
}

std::optional<CommandResult> DocumentSession::Impl::PlaceAgain(const FeatureNode& f, std::vector<BodyRecord>& targetBodies) const {
    const BodyRecord* last = LastPlaced(f);
    if (!last) {
        return std::nullopt;
    }
    targetBodies.push_back(*last);
    return CommandResult::Success(f.name, {f.outputBodyId}, {f.id});
}

const BodyRecord* DocumentSession::Impl::LastPlaced(const FeatureNode& f) const {
    const auto last = placedBodies.find(f.id);
    if (last == placedBodies.end()) {
        return nullptr;
    }
    const auto same = [](const kernel::Vec3& a, const kernel::Vec3& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    };
    const FeatureNode& old = last->second.feature;
    if (old.component != f.component || old.name != f.name || old.outputBodyId != f.outputBodyId ||
        !same(old.plane.origin, f.plane.origin) || !same(old.plane.normal, f.plane.normal) ||
        !same(old.plane.xDir, f.plane.xDir)) {
        return nullptr;
    }
    return &last->second.body;
}

void DocumentSession::Impl::PlaceAhead(std::size_t first) {
    std::vector<std::string> ids;
    std::vector<kernel::CopyToPlace> wanted;
    for (std::size_t i = first; i < features.size(); ++i) {
        const FeatureNode& f = features[i];
        if (f.type == FeatureType::Component && !f.suppressed && !f.rolledBack && f.component && !f.component->shape.IsNull() && !LastPlaced(f)) {
            ids.push_back(f.id);
            wanted.push_back({f.component->shape, f.plane});
        }
    }
    auto made = kernel::PlaceCopies(wanted);
    for (std::size_t i = 0; i < made.size(); ++i) {
        if (made[i]) {
            madeAhead.emplace(std::move(ids[i]), std::move(made[i].value));
        }
    }
}

CommandResult DocumentSession::Impl::RebuildAllBodies(LaterFailures failures) {
    std::set<std::string> failedBefore;
    for (auto& f : features) {
        if (f.type == FeatureType::Component && !f.suppressed) {
            f.notLoaded = false;
            if (f.component && f.component->read) {
                f.component = f.component->read();
            }
        }
        if (!f.error.empty()) {
            failedBefore.insert(f.id);
        }
    }
    const bool bodiesFirst = AssemblyModel::NeedsBodies(features);
    if (!bodiesFirst) {
        SolveConstraints({});
    } else {
        constraintErrors.clear();
    }
    std::vector<BodyRecord> rebuiltBodies;
    auto result = EvaluateAll(rebuiltBodies);
    if (bodiesFirst && (SolveConstraints(rebuiltBodies) || !constraintErrors.empty())) {
        rebuiltBodies.clear();
        result = EvaluateAll(rebuiltBodies);
    }
    std::erase_if(result.failedFeatureIds, [&](const auto& id) { return failedBefore.contains(id); });
    if (failures == LaterFailures::Refuse && !result.failedFeatureIds.empty()) {
        return Failed(result.failedFeatureIds);
    }
    bodies = std::move(rebuiltBodies);
    std::erase_if(placedBodies, [&](const auto& entry) { return !FindFeature(entry.first); });
    return result;
}

CommandResult DocumentSession::Impl::EvaluateAll(std::vector<BodyRecord>& rebuiltBodies) {
    CommandResult result = CommandResult::Success("Rebuild");
    steps.clear();
    std::set<std::string> repeated;
    for (const auto& f : features) {
        repeated.insert(f.referenceFeatureIds.begin(), f.referenceFeatureIds.end());
    }
    const auto start = checkpoints.Begin(features, repeated, constraintErrors);
    for (std::size_t i = 0; i < start.index; ++i) {
        const auto& same = checkpoints.At(i);
        if (same.tools) {
            steps[same.feature.id] = *same.tools;
        }
        Report(same, result);
    }
    if (start.bodies) {
        rebuiltBodies = *start.bodies;
    }
    PlaceAhead(start.index);
    for (std::size_t i = start.index; i < features.size(); ++i) {
        checkpoints.Before(i, rebuiltBodies);
        auto rebuilt = EvaluateNext(features[i], repeated.contains(features[i].id), rebuiltBodies);
        Report(rebuilt, result);
        checkpoints.Add(std::move(rebuilt));
    }
    checkpoints.Before(features.size(), rebuiltBodies);
    madeAhead.clear();
    return result;
}

RebuiltFeature DocumentSession::Impl::EvaluateNext(FeatureNode& f, bool isRepeated, std::vector<BodyRecord>& rebuiltBodies) {
    RebuiltFeature rebuilt;
    f.error.clear();
    if (const auto held = constraintErrors.find(f.id); held != constraintErrors.end()) {
        rebuilt.constraintError = held->second;
    }
    if (isRepeated) {
        rebuilt.tools.emplace();
    }
    if (!f.suppressed && !f.rolledBack) {
        const bool isPart = f.type == FeatureType::Component && !isRepeated;
        auto again = isPart ? PlaceAgain(f, rebuiltBodies) : std::nullopt;
        auto evaluated = again        ? std::move(*again)
                         : isRepeated ? EvaluateSteps(f, rebuiltBodies)
                                      : EvaluateFeature(f, rebuiltBodies);
        if (isPart && !again && evaluated.ok && !evaluated.affectedBodyIds.empty()) {
            placedBodies[f.id] = {f, rebuiltBodies.back()};
        }
        if (!evaluated.ok) {
            f.error = evaluated.error.empty() ? "This feature cannot be built" : evaluated.error;
        } else {
            rebuilt.bodyIds = std::move(evaluated.affectedBodyIds);
        }
        if (const auto found = steps.find(f.id); isRepeated && found != steps.end()) {
            rebuilt.tools = found->second;
        }
    }
    rebuilt.feature = f;
    return rebuilt;
}

void DocumentSession::Impl::Report(const RebuiltFeature& rebuilt, CommandResult& result) {
    const FeatureNode& f = rebuilt.feature;
    if (f.suppressed || f.rolledBack) {
        return;
    }
    if (!f.error.empty()) {
        result.failedFeatureIds.push_back(f.id);
        return;
    }
    result.affectedFeatureIds.push_back(f.id);
    for (const auto& id : rebuilt.bodyIds) {
        if (std::find(result.affectedBodyIds.begin(), result.affectedBodyIds.end(), id) == result.affectedBodyIds.end()) {
            result.affectedBodyIds.push_back(id);
        }
    }
}

CommandResult DocumentSession::Impl::Failed(const std::vector<std::string>& ids) const {
    const FeatureNode& first = *FindFeature(ids.front());
    std::string message = "Feature " + NameOf(first) + " failed: " + first.error;
    if (ids.size() > 1) {
        message += ". Features that fail as well: ";
        for (std::size_t i = 1; i < ids.size(); ++i) {
            message += (i == 1 ? "" : ", ") + NameOf(*FindFeature(ids[i]));
        }
    }
    auto result = CommandResult::Failure("Rebuild", std::move(message));
    result.failedFeatureIds = ids;
    return result;
}

} // namespace spark3d::document
