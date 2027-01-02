#include "document_session_impl.hpp"

#include "face_edit_operations.hpp"
#include "molded_features.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "topology_ids.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

/// A sketch at a place of its own, such as one that came from another document.
bool LiesFree(const FeatureNode& f) {
    const auto plane = f.parameters.find(param::kPlane);
    return f.type == FeatureType::Sketch && f.targetFaceId.empty() && f.referenceFeatureId.empty() && plane != f.parameters.end() &&
           plane->second == static_cast<double>(StandardPlane::Free);
}

} // namespace

std::string UnknownParameterError(FeatureType type, std::string_view name) {
    if (IsKnownParameter(type, name)) {
        return {};
    }
    std::string message = "Unknown parameter '" + std::string(name) + "'. ";
    const auto& allowed = AllowedParameters(type);
    if (allowed.empty()) {
        return message + "This feature has no parameters.";
    }
    message += "This feature has: ";
    for (std::size_t i = 0; i < allowed.size(); ++i) {
        message += (i == 0 ? "" : ", ") + std::string(allowed[i]);
    }
    return message;
}

std::string UnknownParameterError(const FeatureNode& f) {
    for (const auto& [name, value] : f.parameters) {
        if (auto error = UnknownParameterError(f.type, name); !error.empty()) {
            return error;
        }
    }
    for (const auto& [name, formula] : f.formulas) {
        if (auto error = UnknownParameterError(f.type, name); !error.empty()) {
            return error;
        }
    }
    return {};
}

std::string NameOf(const FeatureNode& f) {
    return f.name.empty() || f.name == f.id ? "'" + f.id + "'" : "'" + f.name + "' (" + f.id + ")";
}

std::vector<FeatureNode>::iterator DocumentSession::Impl::Locate(std::string_view id) {
    return std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; });
}

std::vector<FeatureNode>::iterator DocumentSession::Impl::EndOfPart() {
    return std::find_if(features.begin(), features.end(), [](const auto& f) { return f.rolledBack; });
}

FeatureNode DocumentSession::Impl::Prepared(FeatureNode f) const {
    if (f.id.empty()) {
        f.id = "feat_" + std::to_string(nextFeatureNum);
    }
    if (f.name.empty()) {
        f.name = f.id;
    }
    const BodyEffect effect = BodyEffectOf(f.type);
    if (f.outputBodyId.empty() &&
        ((effect == BodyEffect::Creates && f.targetBodyId.empty()) || effect == BodyEffect::AddsNew)) {
        f.outputBodyId = "body_" + std::to_string(nextBodyNum);
    }
    f.rolledBack = false;
    f.error.clear();
    return f;
}

/// A command names the new feature first, also when it rebuilt the others.
static void PutFirst(const std::string& id, CommandResult& result) {
    std::erase(result.affectedFeatureIds, id);
    result.affectedFeatureIds.insert(result.affectedFeatureIds.begin(), id);
}

CommandResult DocumentSession::Impl::Append(FeatureNode feature) {
    if (FindFeature(feature.id) != nullptr) {
        return CommandResult::Failure("AddFeature", "Duplicate feature ID: '" + feature.id + "'");
    }
    if (auto error = UnknownParameterError(feature); !error.empty()) {
        return CommandResult::Failure("AddFeature", std::move(error));
    }
    if (auto error = ApplyFormulas(feature); !error.empty()) {
        return CommandResult::Failure("AddFeature", std::move(error));
    }
    if (auto error = TakeSource(feature); !error.empty()) {
        return CommandResult::Failure("AddFeature", std::move(error));
    }
    nextFeatureNum = std::max(nextFeatureNum, NumberOfFeature(feature.id)) + 1; // Never gives a number twice.
    const BodyEffect effect = BodyEffectOf(feature.type);
    if ((effect == BodyEffect::Creates || effect == BodyEffect::AddsNew) &&
        !feature.outputBodyId.empty() && !FindBody(feature.outputBodyId)) {
        ++nextBodyNum;
    }
    if (feature.type == FeatureType::Constraint) {
        const std::string id = feature.id;
        features.insert(EndOfPart(), std::move(feature));
        auto result = RebuildAllBodies();
        const FeatureNode& added = *FindFeature(id);
        if (result.ok && !added.error.empty()) {
            return CommandResult::Failure("AddFeature", added.error);
        }
        PutFirst(id, result);
        return result;
    }
    if (feature.type == FeatureType::MoldedElement) {
        const auto place = PlaceOfElement(features, feature);
        if (!place.error.empty()) {
            return CommandResult::Failure("AddFeature", place.error);
        }
        if (place.index < static_cast<std::size_t>(EndOfPart() - features.begin())) {
            return InsertElement(std::move(feature), place);
        }
    }
    auto evaluated = EvaluateFeature(feature, bodies);
    if (evaluated.ok) {
        if (auto error = WhyFacesStay(feature, bodies); !error.empty()) {
            return CommandResult::Failure("AddFeature", std::move(error));
        }
        features.insert(EndOfPart(), feature);
    }
    return evaluated;
}

CommandResult DocumentSession::Impl::InsertElement(FeatureNode element, const MoldedPlace& place) {
    const std::string id = element.id;
    const auto at = [&](std::size_t i) { return features.begin() + static_cast<std::ptrdiff_t>(i); };
    std::vector<FeatureNode> moved;
    for (auto i = place.sketches.rbegin(); i != place.sketches.rend(); ++i) {
        moved.insert(moved.begin(), *at(*i));
        features.erase(at(*i));
    }
    moved.push_back(std::move(element));
    features.insert(at(place.index), moved.begin(), moved.end());
    auto result = RebuildAllBodies();
    const FeatureNode& added = *FindFeature(id);
    if (result.ok && !added.error.empty()) {
        return CommandResult::Failure("AddFeature", added.error);
    }
    PutFirst(id, result);
    return result;
}

FeatureNode DocumentSession::Impl::Prepared(FeatureNode f, const FeatureNode& current) const {
    f.outputBodyId = current.outputBodyId;
    if (BodyEffectOf(f.type) == BodyEffect::Creates &&
        f.targetBodyId.empty() != current.targetBodyId.empty()) {
        f.outputBodyId.clear(); // It changes a body now instead of making one, or the reverse.
    }
    f = Prepared(std::move(f));
    f.rolledBack = current.rolledBack;
    f.error = current.error;
    f.inLibraryOrder = f.type == current.type && current.inLibraryOrder;
    f.madeNames = f.type == current.type && f.targetBodyId == current.targetBodyId ? current.madeNames : std::vector<MadeName>();
    const auto joins = [](const FeatureNode& node) {
        const auto asBuilt = node.parameters.find(param::kAsBuilt);
        return std::make_tuple(node.toolBodyId, node.toolFaceId, node.targetBodyId, node.toolBodyIds,
                               asBuilt != node.parameters.end() && asBuilt->second != 0.0);
    };
    if (joins(f) != joins(current)) {
        f.frames.clear(); // It takes the parts as they are now.
    }
    return f;
}

std::vector<FeatureNode> DocumentSession::Impl::WithoutFailed() const {
    std::vector<FeatureNode> active;
    std::copy_if(features.begin(), features.end(), std::back_inserter(active),
                 [](const auto& f) { return IsActive(f); });
    return active;
}

CommandResult DocumentSession::AddFeature(const FeatureNode& featureInput) {
    const FeatureNode feature = impl_->Prepared(featureInput);
    return ExecuteTransaction("AddFeature:" + feature.id, [&]() { return impl_->Append(feature); });
}

CommandResult DocumentSession::AddFeatures(const std::vector<FeatureNode>& features) {
    return ExecuteTransaction("AddFeatures", [&]() -> CommandResult {
        auto all = CommandResult::Success("AddFeatures");
        for (const auto& feature : features) {
            auto added = impl_->Append(impl_->Prepared(feature));
            if (!added.ok) {
                return added;
            }
            const auto collect = [](auto& to, const auto& from) { to.insert(to.end(), from.begin(), from.end()); };
            collect(all.affectedBodyIds, added.affectedBodyIds);
            collect(all.affectedFeatureIds, added.affectedFeatureIds);
            collect(all.lostReferences, added.lostReferences);
        }
        return all;
    });
}

CommandResult DocumentSession::SetParameter(
    std::string_view featureId,
    std::string_view paramName,
    double value) {
    return ExecuteTransaction(
        "SetParameter:" + std::string(featureId) + "." + std::string(paramName),
        [&]() -> CommandResult {
            FeatureNode* f = impl_->FindFeature(featureId);
            if (!f) {
                return CommandResult::Failure(
                    "SetParameter", "Feature not found: '" + std::string(featureId) + "'");
            }
            if (auto error = UnknownParameterError(f->type, paramName); !error.empty()) {
                return CommandResult::Failure("SetParameter", std::move(error));
            }
            if (paramName == param::kOffset && LiesFree(*f)) {
                return CommandResult::Failure("SetParameter",
                                              "This sketch does not lie on a face or a work plane, so it has no offset. "
                                              "Redefine it on a plane first");
            }
            const FeatureNode before = *f;
            f->parameters[std::string(paramName)] = value;
            f->formulas.erase(std::string(paramName));
            if (paramName == param::kThickness && MakesSheet(*f)) {
                for (const auto& own : SheetValuesThatFollow(before, *f, SheetRuleFor(*this), impl_->FormulaValues())) {
                    Impl::Take(*f, own);
                }
                impl_->FoldsFollow(before, *f, SheetRuleFor(*this));
            }
            return impl_->RebuildAllBodies();
        });
}

CommandResult DocumentSession::Rebuild() {
    return ExecuteTransaction("Rebuild", [&]() -> CommandResult {
        impl_->checkpoints.Clear(); // Whoever asks for this wants everything made anew.
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::UpdateFeature(const FeatureNode& feature, LaterFailures later) {
    return ExecuteTransaction("UpdateFeature:" + feature.id, [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(feature.id);
        if (!f || f->type != feature.type) {
            return CommandResult::Failure("UpdateFeature", "Feature not found: '" + feature.id + "'");
        }
        FeatureNode updated = impl_->Prepared(feature, *f);
        if (auto error = UnknownParameterError(updated); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        if (auto error = impl_->ApplyFormulas(updated); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        bool parametersChanged = false;
        if (auto error = impl_->TakeSource(updated, &parametersChanged); !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        const bool otherFaces = updated.targetFaceIds != f->targetFaceIds;
        impl_->Claim(updated.outputBodyId);
        if (updated.name != f->name && !f->name.empty()) {
            for (auto& rule : impl_->rules) {
                rule.text = RenameInQuotes(rule.text, f->name, updated.name);
            }
        }
        if (MakesSheet(updated) && MakesSheet(*f)) {
            impl_->FoldsFollow(*f, updated, SheetRuleFor(*this));
        }
        *f = std::move(updated);
        if (parametersChanged) {
            if (auto error = impl_->ApplyAllFormulas(); !error.empty()) {
                return CommandResult::Failure("UpdateFeature", std::move(error));
            }
        }
        auto result = impl_->RebuildAllBodies(later);
        if (result.ok && !f->error.empty()) {
            return impl_->Failed({f->id});
        }
        if (auto error = WhyFacesStay(*f, impl_->bodies); result.ok && otherFaces && !error.empty()) {
            return CommandResult::Failure("UpdateFeature", std::move(error));
        }
        return result;
    });
}

CommandResult DocumentSession::RemoveFeature(std::string_view featureId, bool withDependents) {
    return ExecuteTransaction("RemoveFeature:" + std::string(featureId), [&]() -> CommandResult {
        const auto found = impl_->Locate(featureId);
        if (found == impl_->features.end()) {
            return CommandResult::Failure(
                "RemoveFeature", "Feature not found: '" + std::string(featureId) + "'");
        }
        const std::string name = NameOf(*found);
        impl_->features.erase(found);
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        // Those that were suppressed together with this one need it as well.
        std::vector<std::string> dependents = std::exchange(result.failedFeatureIds, {});
        for (const auto& f : impl_->features) {
            if (f.suppressedWith == featureId) {
                dependents.push_back(f.id);
            }
        }
        if (dependents.empty()) {
            return result;
        }
        if (!withDependents) {
            std::string message = "Other features need " + name + ": ";
            for (std::size_t i = 0; i < dependents.size(); ++i) {
                message += (i == 0 ? "" : ", ") + NameOf(*impl_->FindFeature(dependents[i]));
            }
            auto failure = CommandResult::Failure("RemoveFeature", std::move(message));
            failure.failedFeatureIds = std::move(dependents);
            return failure;
        }
        // They are not part of the rebuilt bodies, so nothing else changes without them.
        std::erase_if(impl_->features, [&](const FeatureNode& f) {
            return std::find(dependents.begin(), dependents.end(), f.id) != dependents.end();
        });
        return result;
    });
}

int DocumentSession::NextFeatureNumber() const {
    return impl_->nextFeatureNum;
}

namespace {

/// The IDs of faces and edges of `after` for those at the same places of `before`
std::map<std::string, std::string> IdsAtSamePlaces(const BodyRecord& before, const BodyRecord& after) {
    std::map<std::string, std::string> newIds;
    const auto match = [&](const auto& oldRefs, const auto& newRefs) {
        using Ref = typename std::decay_t<decltype(newRefs)>::value_type;
        std::vector<decltype(Ref::info)> infos;
        for (const Ref& ref : newRefs) {
            infos.push_back(ref.info);
        }
        const auto links = MatchByPosition(oldRefs, infos);
        for (std::size_t i = 0; i < links.size(); ++i) {
            if (!links[i].empty()) {
                newIds[oldRefs[i].id] = newRefs[static_cast<std::size_t>(links[i].front())].id;
            }
        }
    };
    match(before.faces.Get(), after.faces.Get());
    match(before.edges.Get(), after.edges.Get());
    return newIds;
}

/// Gives a feature the new IDs of the faces and edges that it uses.
void RenameSources(FeatureNode& f, const std::function<void(std::string&)>& rename) {
    rename(f.targetFaceId);
    rename(f.toolFaceId);
    std::for_each(f.targetFaceIds.begin(), f.targetFaceIds.end(), rename);
    std::for_each(f.targetEdgeIds.begin(), f.targetEdgeIds.end(), rename);
    std::for_each(f.toolEdgeIds.begin(), f.toolEdgeIds.end(), rename);
    if (f.sketch) {
        SketchData sketch = *f.sketch;
        for (auto& curve : sketch.curves) {
            rename(curve.sourceEdgeId);
        }
        f.sketch = std::make_shared<const SketchData>(std::move(sketch));
    }
    if (f.space) {
        SpaceSketch sketch = *f.space;
        for (auto& point : sketch.points) {
            if (point.anchor) {
                rename(point.anchor->edgeId);
            }
        }
        f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
    }
}

} // namespace

CommandResult DocumentSession::ReplaceFeature(
    std::string_view featureId, const std::vector<FeatureNode>& replacement) {
    return ExecuteTransaction("ReplaceFeature:" + std::string(featureId), [&]() -> CommandResult {
        const auto fail = [](std::string why) { return CommandResult::Failure("ReplaceFeature", std::move(why)); };
        const auto found = impl_->Locate(featureId);
        if (found == impl_->features.end()) {
            return fail("Feature not found: '" + std::string(featureId) + "'");
        }
        if (!IsActive(*found)) {
            return fail(NameOf(*found) + " is not part of the model right now");
        }
        const std::string bodyId = found->outputBodyId;
        if (bodyId.empty() || replacement.empty()) {
            return fail(NameOf(*found) + " cannot be replaced");
        }
        // The body right after the place where the features change, before and after the change.
        const auto bodyAt = [&](std::size_t count) {
            std::vector<BodyRecord> bodies;
            for (std::size_t i = 0; i < count; ++i) {
                FeatureNode f = impl_->features[i];
                if (IsActive(f)) {
                    impl_->EvaluateFeature(f, bodies);
                }
            }
            const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == bodyId; });
            return body == bodies.end() ? BodyRecord() : std::move(*body);
        };
        const auto place = static_cast<std::size_t>(found - impl_->features.begin());
        const BodyRecord before = bodyAt(place + 1);

        impl_->features.erase(found);
        std::vector<FeatureNode> added;
        for (const auto& feature : replacement) {
            FeatureNode f = impl_->Prepared(feature);
            const auto same = [&](const FeatureNode& other) { return other.id == f.id; };
            if (impl_->FindFeature(f.id) != nullptr || std::any_of(added.begin(), added.end(), same)) {
                return fail("Duplicate feature ID: '" + f.id + "'");
            }
            if (auto error = UnknownParameterError(f); !error.empty()) {
                return fail(std::move(error));
            }
            if (auto error = impl_->ApplyFormulas(f); !error.empty()) {
                return fail(std::move(error));
            }
            ++impl_->nextFeatureNum;
            added.push_back(std::move(f));
        }
        impl_->features.insert(impl_->features.begin() + static_cast<std::ptrdiff_t>(place), added.begin(), added.end());
        const BodyRecord after = bodyAt(place + added.size());
        if (after.id.empty()) {
            return fail("The new features do not make the body '" + bodyId + "'");
        }

        // The faces and edges have new IDs now. Later features go on with the ones at the same places.
        const auto newIds = IdsAtSamePlaces(before, after);
        const auto rename = [&](std::string& id) {
            // A piece of a split face is called like the face, with ".s" and a number.
            const auto base = id.substr(0, id.find(".s"));
            if (const auto it = newIds.find(base); it != newIds.end()) {
                id = it->second + id.substr(base.size());
            }
        };
        for (std::size_t i = place + added.size(); i < impl_->features.size(); ++i) {
            RenameSources(impl_->features[i], rename);
        }
        for (auto& group : impl_->boundaryGroups) {
            std::for_each(group.faceIds.begin(), group.faceIds.end(), rename);
        }
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::SetSuppressed(std::string_view featureId, bool suppressed) {
    return ExecuteTransaction("SetSuppressed:" + std::string(featureId), [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(featureId);
        if (!f) {
            return CommandResult::Failure(
                "SetSuppressed", "Feature not found: '" + std::string(featureId) + "'");
        }
        if (f->suppressed == suppressed) {
            return CommandResult::Failure(
                "SetSuppressed", NameOf(*f) + (suppressed ? " is already suppressed" : " is not suppressed"));
        }
        f->suppressed = suppressed;
        f->suppressedWith.clear();
        if (!suppressed) {
            for (auto& other : impl_->features) {
                if (other.suppressedWith == featureId) {
                    other.suppressed = false;
                    other.suppressedWith.clear();
                }
            }
            if (auto error = impl_->TakeAllSources(); !error.empty()) {
                return CommandResult::Failure("SetSuppressed", std::move(error));
            }
            return impl_->RebuildAllBodies();
        }
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        for (const auto& id : result.failedFeatureIds) {
            FeatureNode& dependent = *impl_->FindFeature(id);
            dependent.error.clear();
            dependent.suppressed = true;
            dependent.suppressedWith = std::string(featureId);
        }
        result.affectedFeatureIds = std::exchange(result.failedFeatureIds, {});
        result.affectedFeatureIds.insert(result.affectedFeatureIds.begin(), std::string(featureId));
        return result;
    });
}

CommandResult DocumentSession::MoveFeature(
    std::string_view featureId, std::string_view beforeFeatureId) {
    return ExecuteTransaction("MoveFeature:" + std::string(featureId), [&]() -> CommandResult {
        auto& features = impl_->features;
        const auto from = impl_->Locate(featureId);
        if (from == features.end() || (!beforeFeatureId.empty() &&
                                       impl_->Locate(beforeFeatureId) == features.end())) {
            return CommandResult::Failure(
                "MoveFeature", "Feature not found: '" +
                                   std::string(from == features.end() ? featureId : beforeFeatureId) + "'");
        }
        if (featureId == beforeFeatureId) {
            return CommandResult::Failure("MoveFeature", "The feature is already at this place");
        }
        FeatureNode moved = std::move(*from);
        const auto oldPlace = from - features.begin();
        features.erase(from);
        const auto to = beforeFeatureId.empty() ? features.end() : impl_->Locate(beforeFeatureId);
        if (to - features.begin() == oldPlace) {
            return CommandResult::Failure("MoveFeature", "The feature is already at this place");
        }
        // Rolled back features stay together at the end.
        moved.rolledBack = to != features.begin() && std::prev(to)->rolledBack;
        features.insert(to, std::move(moved));
        auto result = impl_->RebuildAllBodies();
        if (!result.ok) {
            result.error = "The feature cannot move there. " + result.error;
        }
        return result;
    });
}

CommandResult DocumentSession::MoveEndOfPart(std::string_view beforeFeatureId) {
    return ExecuteTransaction("MoveEndOfPart", [&]() -> CommandResult {
        const auto end = impl_->Locate(beforeFeatureId);
        if (end == impl_->features.end() && !beforeFeatureId.empty()) {
            return CommandResult::Failure(
                "MoveEndOfPart", "Feature not found: '" + std::string(beforeFeatureId) + "'");
        }
        if (end == impl_->EndOfPart()) {
            return CommandResult::Failure("MoveEndOfPart", "The end of the part is already there");
        }
        for (auto it = impl_->features.begin(); it != impl_->features.end(); ++it) {
            it->rolledBack = it >= end;
        }
        // Rolling forward must always work. What no longer fits is marked instead.
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

} // namespace spark3d::document
