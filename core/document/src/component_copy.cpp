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

namespace {

/// Copies parts with their constraints
class PartCopying {
public:
    PartCopying(const DocumentState& state, const std::vector<std::string>& bodyIds, const kernel::Vec3& offset,
                const std::map<std::string, ConstraintSide>& outside)
        : state_(state), bodyIds_(bodyIds), offset_(offset), outside_(outside) {}

    std::vector<FeatureNode> Run();

private:
    std::string Free(const std::string& name);
    void Add(FeatureNode f);
    bool IsCopied(const std::string& id);
    /// An ID of something on a body begins with the ID of the body.
    ConstraintSide Moved(const ConstraintSide& side);
    void CopyParts();
    void CopyConstraints();

    const DocumentState& state_;
    const std::vector<std::string>& bodyIds_;
    const kernel::Vec3& offset_;
    const std::map<std::string, ConstraintSide>& outside_;
    std::set<std::string> names_;
    std::vector<FeatureNode> out_;
    std::map<std::string, std::string> newBody_;
    std::map<std::string, std::string> newFeature_;
    int nextBody_ = 0;
};

std::vector<FeatureNode> PartCopying::Run() {
    for (const auto& f : state_.features) {
        names_.insert(f.name);
    }
    nextBody_ = state_.nextBodyNum;

    CopyParts();
    CopyConstraints();
    return out_;
}

std::string PartCopying::Free(const std::string& name) {
    const std::string base = name.substr(0, name.find_last_not_of("0123456789") + 1);
    for (int number = 1;; ++number) {
        if (auto next = base + std::to_string(number); names_.insert(next).second) {
            return next;
        }
    }
}

void PartCopying::Add(FeatureNode f) {
    const std::string id = "feat_" + std::to_string(state_.nextFeatureNum + static_cast<int>(out_.size()));
    newFeature_[f.id] = id;
    f.id = id;
    f.name = Free(f.name);
    out_.push_back(std::move(f));
}

bool PartCopying::IsCopied(const std::string& id) {
    return newBody_.contains(id);
}

ConstraintSide PartCopying::Moved(const ConstraintSide& side) {
    ConstraintSide to{newBody_.at(side.bodyId), side.itemId};
    if (side.itemId.starts_with(side.bodyId + "/")) {
        to.itemId = to.bodyId + side.itemId.substr(side.bodyId.size());
    }
    for (const auto& [before, after] : newFeature_) {
        if (side.itemId == JointOriginId(side.bodyId, before)) {
            to.itemId = JointOriginId(to.bodyId, after);
        }
    }
    return to;
}

void PartCopying::CopyParts() {
    for (const auto& f : state_.features) {
        if (f.type != FeatureType::Component || !IsActive(f) ||
            std::find(bodyIds_.begin(), bodyIds_.end(), f.outputBodyId) == bodyIds_.end()) {
            continue;
        }
        FeatureNode part = f;
        part.outputBodyId = "body_" + std::to_string(nextBody_++);
        newBody_[f.outputBodyId] = part.outputBodyId;
        part.plane.origin = {f.plane.origin.x + offset_.x, f.plane.origin.y + offset_.y, f.plane.origin.z + offset_.z};
        part.parameters[param::kGrounded] = 0.0;
        part.toolBodyIds.clear();
        Add(std::move(part));
    }
    for (const auto& f : state_.features) {
        if (f.type == FeatureType::JointOrigin && IsActive(f) && IsCopied(f.targetBodyId)) {
            FeatureNode origin = f;
            origin.targetFaceId = Moved({f.targetBodyId, f.targetFaceId}).itemId;
            if (!f.toolFaceId.empty()) {
                origin.toolFaceId = Moved({f.targetBodyId, f.toolFaceId}).itemId;
                origin.toolBodyId = newBody_.at(f.targetBodyId);
            }
            origin.targetBodyId = newBody_.at(f.targetBodyId);
            Add(std::move(origin));
        }
    }
}

void PartCopying::CopyConstraints() {
    for (const bool links : {false, true}) { // A link needs its joints first.
        for (const auto& f : state_.features) {
            if (f.type != FeatureType::Constraint || !IsActive(f) || IsLinkOfJoints(f) != links) {
                continue;
            }
            FeatureNode copy = f;
            if (links) {
                const auto& joints = f.referenceFeatureIds;
                if (!std::all_of(joints.begin(), joints.end(), [&](const auto& id) { return newFeature_.contains(id); })) {
                    continue;
                }
                for (auto& id : copy.referenceFeatureIds) {
                    id = newFeature_.at(id);
                }
            } else if (IsSetOfParts(f)) {
                if (!std::all_of(f.toolBodyIds.begin(), f.toolBodyIds.end(), [this](const std::string& id) { return IsCopied(id); })) {
                    continue;
                }
                for (auto& id : copy.toolBodyIds) {
                    id = newBody_.at(id);
                }
            } else {
                const bool tool = IsCopied(f.toolBodyId);
                const bool target = IsCopied(f.targetBodyId);
                const auto place = outside_.find(f.id);
                if ((!tool && !target) || (tool != target && place == outside_.end())) {
                    continue;
                }
                const auto first = tool ? Moved({f.toolBodyId, f.toolFaceId}) : place->second;
                const auto second = target ? Moved({f.targetBodyId, f.targetFaceId}) : place->second;
                copy.toolBodyId = first.bodyId;
                copy.toolFaceId = first.itemId;
                copy.targetBodyId = second.bodyId;
                copy.targetFaceId = second.itemId;
                for (auto& id : copy.targetFaceIds) { // The middle of a symmetry
                    if (const std::string body = BodyOfItem(id); IsCopied(body)) {
                        id = Moved({body, id}).itemId;
                    }
                }
            }
            Add(std::move(copy));
        }
    }
}

} // namespace

std::vector<FeatureNode> CopyWithConstraints(const DocumentState& state, const std::vector<std::string>& bodyIds,
                                             const kernel::Vec3& offset, const std::map<std::string, ConstraintSide>& outside) {
    return PartCopying(state, bodyIds, offset, outside).Run();
}

} // namespace spark3d::document
