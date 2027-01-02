#include "document_session_impl.hpp"

#include "basic_features.hpp"
#include "face_origins.hpp"
#include "feature_operations.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/face_order.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "target_bodies.hpp"
#include "topology_ids.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

bool MovesItsBody(FeatureType type) {
    return type == FeatureType::Mate || type == FeatureType::Joint || type == FeatureType::MoveBody ||
           type == FeatureType::ScaleBody;
}

/// Gives the faces or edges of a new body the IDs that they have in the part they come from.
template <typename Ref>
void TakeIds(Shared<std::vector<Ref>>& shared, const std::vector<std::string>& ids, const std::string& prefix,
             Shared<std::set<std::string>>& sharedIds) {
    if (ids.size() != shared.size()) {
        return;
    }
    EditBoth(shared, sharedIds, [&](auto& refs, auto& usedIds) {
        for (auto& ref : refs) {
            usedIds.erase(ref.id);
            ref.id = prefix + ids[static_cast<std::size_t>(ref.currentIndex)];
        }
        for (const auto& ref : refs) {
            usedIds.insert(ref.id);
        }
    });
}

/// Puts what a shape operation made into the bodies, and notes in `f` what later features need of it.
CommandResult TakeOutcome(FeatureNode& f, const FeatureOutcome& outcome, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    if (outcome.plane) {
        f.plane = *outcome.plane; // Later features find the sketch here.
    }
    if (f.type == FeatureType::Sketch3D) {
        f.curves = outcome.curves;
        f.space = outcome.space ? outcome.space : f.space;
    }
    if (!outcome.frames.empty()) {
        f.frames = outcome.frames;
    }
    std::vector<std::string> affected = outcome.removedBodyIds;
    std::erase_if(targets.All(), [&](const BodyRecord& b) {
        return std::find(affected.begin(), affected.end(), b.id) != affected.end();
    });
    const auto* history = outcome.history ? &*outcome.history : nullptr;
    for (std::size_t i = 0; i < outcome.copies.size(); ++i) {
        if (outcome.copies[i].IsNull()) {
            continue; // Left out of the pattern. The others keep their IDs.
        }
        targets.All().push_back(
            CopyOf(*targets.Find(f.targetBodyId), CopyBodyId(f, i), f.name, outcome.copies[i],
                   f.type != FeatureType::Mirror));
        affected.push_back(targets.All().back().id);
    }
    if (!outcome.changedTarget.IsNull()) {
        targets.Put(f.targetBodyId, f.name, outcome.changedTarget, history);
        affected.push_back(f.targetBodyId);
        history = nullptr;
    }
    if (!outcome.shape.IsNull()) {
        if (outcome.onlyMoved) {
            MoveBody(*targets.Find(outId), outcome.shape);
        } else {
            BodyRecord& body = targets.Put(outId, outcome.bodyName.empty() ? f.name : outcome.bodyName,
                                          outcome.shape, history);
            if (outcome.openBends) {
                body.openBends = *outcome.openBends;
            }
            if (outcome.molded) {
                body.molded = outcome.molded;
            }
            if (!outcome.newFaceIds.empty()) {
                TakeIds(body.faces, outcome.newFaceIds, body.id + "/face/", body.usedIds);
                TakeIds(body.edges, outcome.newEdgeIds, body.id + "/edge/", body.usedIds);
            }
            if (outcome.faceIds && outcome.edgeIds) {
                TakeIds(body.faces, *outcome.faceIds, body.id + "/face/", body.usedIds);
                TakeIds(body.edges, *outcome.edgeIds, body.id + "/edge/", body.usedIds);
                body.valid = body.shape.Impl(); // Checked when the part file was read
            }
        }
        affected.push_back(outId);
    }
    for (const auto& other : outcome.others) {
        targets.Put(other.id, other.name, other.shape, other.history ? &*other.history : nullptr);
        affected.push_back(other.id);
    }
    return CommandResult::Success(f.name, std::move(affected), {f.id});
}

} // namespace

CommandResult DocumentSession::Impl::EvaluateSteps(FeatureNode& f, std::vector<BodyRecord>& targetBodies) const {
    const std::vector<BodyRecord> before = targetBodies;
    std::vector<ToolStep> found;
    const auto result = EvaluateFeature(f, targetBodies, &found);
    if (result.ok && found.empty() && !MovesItsBody(f.type)) {
        const auto add = [&](kernel::BooleanOp op, const kernel::Shape& from, const kernel::Shape& minus) {
            const auto rest = kernel::KernelAdapter::Boolean(from, minus, kernel::BooleanOp::Cut);
            const auto volume = rest ? kernel::KernelAdapter::ComputeVolume(rest.value)
                                     : kernel::Result<double>::Failure({});
            if (volume && volume.value > 1.0e-6) {
                found.push_back({op, rest.value});
            }
        };
        for (const auto& body : targetBodies) {
            const auto old = std::find_if(before.begin(), before.end(),
                                          [&](const BodyRecord& b) { return b.id == body.id; });
            if (old == before.end()) {
                found.push_back({kernel::BooleanOp::Fuse, body.shape});
            } else if (old->shape.Impl() != body.shape.Impl()) {
                add(kernel::BooleanOp::Cut, old->shape, body.shape);
                add(kernel::BooleanOp::Fuse, body.shape, old->shape);
            }
        }
    }
    if (result.ok) {
        steps[f.id] = std::move(found);
    }
    return result;
}

kernel::Result<std::vector<ToolStep>> DocumentSession::Impl::StepsOf(const std::string& featureId) const {
    using Out = kernel::Result<std::vector<ToolStep>>;
    if (!steps.contains(featureId)) {
        std::vector<BodyRecord> scratch;
        for (FeatureNode f : features) {
            if (!IsActive(f)) {
                continue;
            }
            if (f.id == featureId) {
                EvaluateSteps(f, scratch);
                break;
            }
            EvaluateFeature(f, scratch);
        }
    }
    const auto it = steps.find(featureId);
    if (it == steps.end() || it->second.empty()) {
        const FeatureNode* f = FindFeature(featureId);
        return Out::Failure((f ? NameOf(*f) : "'" + featureId + "'") + " cannot be repeated");
    }
    return Out::Success(it->second);
}

CommandResult DocumentSession::Impl::EvaluateFeature(FeatureNode& f, std::vector<BodyRecord>& targetBodies,
                                                     std::vector<ToolStep>* stepsOut) const {
    if (f.suppressed) {
        return CommandResult::Success("SkipSuppressed", {}, {f.id});
    }

    const kernel::LibraryFaceOrder order(f.inLibraryOrder);
    TargetBodies targets(targetBodies, f.id);

    // A mesh can be placed, scaled and changed as a mesh. Everything else needs faces and edges.
    if (f.type != FeatureType::MoveBody && f.type != FeatureType::ScaleBody && f.type != FeatureType::MeshEdit &&
        f.type != FeatureType::Lattice) {
        std::vector<std::string> used = f.toolBodyIds;
        used.push_back(f.targetBodyId);
        if (f.type != FeatureType::ScanSolid && f.type != FeatureType::FreeSurface) {
            used.push_back(f.toolBodyId);
        }
        for (const auto& id : used) {
            const BodyRecord* body = targets.Find(id);
            if (body && kernel::IsMesh(body->shape)) {
                return CommandResult::Failure(
                    f.name, "'" + (body->name.empty() ? id : body->name) + "' is a mesh. Convert it to a solid first");
            }
        }
    }

    if (f.type == FeatureType::Constraint) {
        // The parts are where it wants them already. A link has joints in place of bodies.
        const std::vector<std::string> held = IsLinkOfJoints(f) ? std::vector<std::string>()
                                              : IsSetOfParts(f) ? f.toolBodyIds
                                                                : std::vector{f.toolBodyId, f.targetBodyId};
        for (const auto& id : held) {
            if (!id.empty() && !targets.Find(id)) { // A plane of the assembly has no body.
                return CommandResult::Failure(f.name, "Body not found: '" + id + "'");
            }
        }
        const auto error = constraintErrors.find(f.id);
        return error == constraintErrors.end() ? CommandResult::Success(f.name, {}, {f.id})
                                               : CommandResult::Failure(f.name, error->second);
    }
    const auto placed = ComponentOfBody(features, f.targetBodyId);
    if (MovesItsBody(f.type) && placed.component) {
        return CommandResult::Failure(
            f.name, placed.pattern ? "This is a copy in a pattern. Move the original part, or change the pattern"
                                   : "This is a placed part. Change its place, or hold it with a constraint or a joint");
    }

    return IsShapeOperation(f.type) ? EvaluateShape(f, targets, stepsOut) : EvaluateBasicFeature(f, targets);
}

CommandResult DocumentSession::Impl::EvaluateShape(FeatureNode& f, TargetBodies& targets, std::vector<ToolStep>* stepsOut) const {
    FeatureContext context;
    context.solveSpace = solveSpace;
    context.targetIsComponent = ComponentOfBody(features, f.targetBodyId).component != nullptr;
    context.findBody = [&](std::string_view id) {
        const BodyRecord* b = targets.Find(id);
        return b ? BodyView{&b->shape, &b->faces.Get(), &b->edges.Get(), b->openBends, b->molded} : BodyView{};
    };
    const auto self = std::find_if(
        features.begin(), features.end(), [&](const auto& other) { return other.id == f.id; });
    // A new feature is not in the list yet. It goes in after every active one.
    context.earlierFeatures = std::span(features.begin(), self);
    if (const auto made = madeAhead.find(f.id); made != madeAhead.end()) {
        context.placed = made->second;
    }
    context.stepsOf = [&](const std::string& id) {
        const bool usable =
            std::any_of(context.earlierFeatures.begin(), context.earlierFeatures.end(),
                        [&](const auto& e) { return e.id == id && IsActive(e); });
        return usable ? StepsOf(id)
                      : kernel::Result<std::vector<ToolStep>>::Failure("Feature not found: '" + id + "'");
    };

    const auto outcome = EvaluateShapeOperation(f, context);
    if (!outcome) {
        return CommandResult::Failure(f.name, outcome.error);
    }
    if (stepsOut) {
        *stepsOut = outcome.value.steps;
    }
    const auto taken = TakeOutcome(f, outcome.value, targets);
    if (taken.ok && outcome.value.newFaceIds.empty() && !outcome.value.faceIds) {
        const auto keep = [&](const std::string& id) {
            if (BodyRecord* body = targets.Find(id)) {
                KeepOrigins(f, context.earlierFeatures, outcome.value.steps, *body);
            }
        };
        keep(f.targetBodyId.empty() ? f.outputBodyId : f.targetBodyId);
        for (const auto& other : outcome.value.others) {
            keep(other.id);
        }
    }
    return taken;
}

} // namespace spark3d::document
