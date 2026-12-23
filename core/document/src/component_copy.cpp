#include "spark3d/document/component_copy.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

bool IsAsBuilt(const FeatureNode& f) {
    const auto found = f.parameters.find(param::kAsBuilt);
    return found != f.parameters.end() && found->second != 0.0;
}

} // namespace

std::vector<OutsideConstraint> OutsideConstraints(const std::vector<FeatureNode>& features, const std::vector<std::string>& bodyIds) {
    const std::set<std::string> copied(bodyIds.begin(), bodyIds.end());
    std::vector<OutsideConstraint> out;
    for (const auto& f : features) {
        if (f.type != FeatureType::Constraint || !IsActive(f) || IsLinkOfJoints(f) || IsSetOfParts(f)) {
            continue;
        }
        const bool tool = copied.contains(f.toolBodyId);
        if (tool == copied.contains(f.targetBodyId)) {
            continue;
        }
        if (tool && IsAsBuilt(f)) {
            continue; // It has no face there that another one could stand for.
        }
        out.push_back({f.id, f.name, tool ? ConstraintSide{f.targetBodyId, f.targetFaceId} : ConstraintSide{f.toolBodyId, f.toolFaceId}});
    }
    return out;
}

std::vector<FeatureNode> CopyWithConstraints(const DocumentState& state, const std::vector<std::string>& bodyIds,
                                             const kernel::Vec3& offset, const std::map<std::string, ConstraintSide>& outside) {
    std::set<std::string> names;
    for (const auto& f : state.features) {
        names.insert(f.name);
    }
    const auto free = [&](const std::string& name) {
        const std::string base = name.substr(0, name.find_last_not_of("0123456789") + 1);
        for (int number = 1;; ++number) {
            if (auto next = base + std::to_string(number); names.insert(next).second) {
                return next;
            }
        }
    };
    std::vector<FeatureNode> out;
    std::map<std::string, std::string> newBody;
    std::map<std::string, std::string> newFeature;
    int nextBody = state.nextBodyNum;
    const auto add = [&](FeatureNode f) {
        const std::string id = "feat_" + std::to_string(state.nextFeatureNum + static_cast<int>(out.size()));
        newFeature[f.id] = id;
        f.id = id;
        f.name = free(f.name);
        out.push_back(std::move(f));
    };
    const auto isCopied = [&](const std::string& id) { return newBody.contains(id); };
    // An ID of something on a body begins with the ID of the body.
    const auto moved = [&](const ConstraintSide& side) {
        ConstraintSide to{newBody.at(side.bodyId), side.itemId};
        if (side.itemId.starts_with(side.bodyId + "/")) {
            to.itemId = to.bodyId + side.itemId.substr(side.bodyId.size());
        }
        for (const auto& [before, after] : newFeature) {
            if (side.itemId == JointOriginId(side.bodyId, before)) {
                to.itemId = JointOriginId(to.bodyId, after);
            }
        }
        return to;
    };

    for (const auto& f : state.features) {
        if (f.type != FeatureType::Component || !IsActive(f) ||
            std::find(bodyIds.begin(), bodyIds.end(), f.outputBodyId) == bodyIds.end()) {
            continue;
        }
        FeatureNode part = f;
        part.outputBodyId = "body_" + std::to_string(nextBody++);
        newBody[f.outputBodyId] = part.outputBodyId;
        part.plane.origin = {f.plane.origin.x + offset.x, f.plane.origin.y + offset.y, f.plane.origin.z + offset.z};
        part.parameters[param::kGrounded] = 0.0;
        part.toolBodyIds.clear();
        add(std::move(part));
    }
    for (const auto& f : state.features) {
        if (f.type == FeatureType::JointOrigin && IsActive(f) && isCopied(f.targetBodyId)) {
            FeatureNode origin = f;
            origin.targetFaceId = moved({f.targetBodyId, f.targetFaceId}).itemId;
            if (!f.toolFaceId.empty()) {
                origin.toolFaceId = moved({f.targetBodyId, f.toolFaceId}).itemId;
                origin.toolBodyId = newBody.at(f.targetBodyId);
            }
            origin.targetBodyId = newBody.at(f.targetBodyId);
            add(std::move(origin));
        }
    }
    for (const bool links : {false, true}) { // A link needs its joints first.
        for (const auto& f : state.features) {
            if (f.type != FeatureType::Constraint || !IsActive(f) || IsLinkOfJoints(f) != links) {
                continue;
            }
            FeatureNode copy = f;
            if (links) {
                const auto& joints = f.referenceFeatureIds;
                if (!std::all_of(joints.begin(), joints.end(), [&](const auto& id) { return newFeature.contains(id); })) {
                    continue;
                }
                for (auto& id : copy.referenceFeatureIds) {
                    id = newFeature.at(id);
                }
            } else if (IsSetOfParts(f)) {
                if (!std::all_of(f.toolBodyIds.begin(), f.toolBodyIds.end(), isCopied)) {
                    continue;
                }
                for (auto& id : copy.toolBodyIds) {
                    id = newBody.at(id);
                }
            } else {
                const bool tool = isCopied(f.toolBodyId);
                const bool target = isCopied(f.targetBodyId);
                const auto place = outside.find(f.id);
                if ((!tool && !target) || (tool != target && place == outside.end())) {
                    continue;
                }
                const auto first = tool ? moved({f.toolBodyId, f.toolFaceId}) : place->second;
                const auto second = target ? moved({f.targetBodyId, f.targetFaceId}) : place->second;
                copy.toolBodyId = first.bodyId;
                copy.toolFaceId = first.itemId;
                copy.targetBodyId = second.bodyId;
                copy.targetFaceId = second.itemId;
                for (auto& id : copy.targetFaceIds) { // The middle of a symmetry
                    if (const std::string body = BodyOfItem(id); isCopied(body)) {
                        id = moved({body, id}).itemId;
                    }
                }
            }
            add(std::move(copy));
        }
    }
    return out;
}

} // namespace spark3d::document
