#include "document_session_impl.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/representations.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

CommandResult DocumentSession::ReloadComponents(ComponentLibrary& library) {
    std::map<std::string, std::shared_ptr<const ComponentPart>> changed;
    for (const auto& f : impl_->features) {
        if (!f.componentFile.empty() && !f.notLoaded) {
            auto part = library.Load(f.componentFile, f.componentConfiguration);
            if (!f.componentCopy.empty() && !IsUsable(*part)) {
                continue; // The copy is all there is.
            }
            const bool stillMissing = f.component && !IsUsable(*part) && !IsUsable(*f.component) && part->error == f.component->error;
            if (part != f.component && !stillMissing) {
                changed[f.id] = std::move(part);
            }
        }
    }
    if (changed.empty()) {
        return CommandResult::Success("ReloadComponents");
    }
    return ExecuteTransaction("ReloadComponents", [&]() -> CommandResult {
        for (auto& f : impl_->features) {
            if (const auto part = changed.find(f.id); part != changed.end()) {
                f.component = part->second;
                f.componentCopy.clear();
            }
        }
        if (auto error = impl_->TakeAllSources(); !error.empty()) {
            return CommandResult::Failure("ReloadComponents", std::move(error));
        }
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

CommandResult DocumentSession::SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded, ComponentLibrary& library) {
    return ExecuteTransaction("SetPartsLoaded", [&]() -> CommandResult {
        const auto* version = impl_->configurations.Find(impl_->configurations.active);
        bool changed = false;
        for (const auto& id : featureIds) {
            FeatureNode* f = impl_->FindFeature(id);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("SetPartsLoaded", "Component not found: '" + id + "'");
            }
            if (loaded ? !f->notLoaded : f->suppressed) {
                continue;
            }
            changed = true;
            if (loaded) {
                f->notLoaded = false;
                f->component = library.Load(*f);
                impl_->Suppress(*f, version && version->suppressed.contains(id) && version->suppressed.at(id), {});
            } else {
                f->suppressed = f->notLoaded = true;
                f->component = library.StandIn(*f);
            }
        }
        if (!changed) {
            return CommandResult::Failure("SetPartsLoaded", loaded ? "These parts are loaded already" : "These parts are not loaded");
        }
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        static_cast<void>(impl_->SuppressDependents(result));
        return result;
    });
}

CommandResult DocumentSession::ReplaceComponents(const std::vector<std::string>& featureIds,
                                                 const std::shared_ptr<const ComponentPart>& part) {
    return ExecuteTransaction("ReplaceComponents", [&]() -> CommandResult {
        if (!part || part->shape.IsNull()) {
            return CommandResult::Failure("ReplaceComponents", part ? part->error : "There is no part to use instead");
        }
        for (const auto& id : featureIds) {
            FeatureNode* f = impl_->FindFeature(id);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("ReplaceComponents", "Component not found: '" + id + "'");
            }
            // A name that the user gave stays.
            if (f->component && f->name.starts_with(f->component->name + ":")) {
                f->name = part->name + f->name.substr(f->component->name.size());
            }
            f->componentFile = part->file;
            f->componentCopy = part->copy;
            f->componentConfiguration = part->configuration;
            f->component = part;
            if (f->notLoaded) {
                impl_->Suppress(*f, false, {});
            }
        }
        return impl_->RebuildAllBodies(LaterFailures::Keep);
    });
}

CommandResult DocumentSession::PutComponentForBody(std::string_view bodyId, const std::vector<std::string>& movedFeatureIds,
                                                   const FeatureNode& component) {
    return ExecuteTransaction("PutComponentForBody:" + std::string(bodyId), [&]() -> CommandResult {
        if (!impl_->FindBody(bodyId)) {
            return CommandResult::Failure("PutComponentForBody", "Body not found: '" + std::string(bodyId) + "'");
        }
        FeatureNode placed = component;
        if (movedFeatureIds.empty()) {
            placed.toolBodyIds = {std::string(bodyId)};
        } else {
            std::erase_if(impl_->features, [&](const FeatureNode& f) {
                return std::find(movedFeatureIds.begin(), movedFeatureIds.end(), f.id) != movedFeatureIds.end();
            });
            if (auto rebuilt = impl_->RebuildAllBodies(); !rebuilt.ok) {
                return rebuilt;
            }
        }
        return impl_->Append(impl_->Prepared(placed));
    });
}

CommandResult DocumentSession::SetComponentPlaces(const std::vector<ComponentPlace>& places) {
    return ExecuteTransaction("SetComponentPlaces", [&]() -> CommandResult {
        for (const auto& part : places) {
            FeatureNode* f = impl_->FindFeature(part.featureId);
            if (!f || f->type != FeatureType::Component) {
                return CommandResult::Failure("SetComponentPlaces", "Component not found: '" + part.featureId + "'");
            }
            f->plane = part.place;
        }
        return impl_->RebuildAllBodies();
    });
}

kernel::Result<std::shared_ptr<ComponentDrag>> DocumentSession::DragComponent(
    std::string_view bodyId, const kernel::Vec3& grabbed) const {
    using Out = kernel::Result<std::shared_ptr<ComponentDrag>>;
    const FeatureNode* f = impl_->ComponentWith(bodyId);
    if (!f || !IsActive(*f)) {
        return Out::Failure("Only placed parts can be dragged");
    }
    auto model = std::make_shared<AssemblyModel>(Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies));
    model->Solve();
    auto drag = AssemblyModel::Drag(std::move(model), bodyId, grabbed);
    return drag ? Out::Success(std::move(drag)) : Out::Failure(NameOf(*f) + " is grounded");
}

kernel::Result<std::shared_ptr<ConstraintDrive>> DocumentSession::DriveConstraint(
    std::string_view featureId, assembly::DrivenValue what, bool stopAtContact) const {
    using Out = kernel::Result<std::shared_ptr<ConstraintDrive>>;
    const FeatureNode* f = impl_->FindFeature(featureId);
    if (!f || !IsActive(*f)) {
        return Out::Failure("The constraint is not there, or suppressed");
    }
    const auto values = DrivenValuesOf(*f);
    if (std::find(values.begin(), values.end(), what) == values.end()) {
        return Out::Failure(NameOf(*f) + " has no value that can be driven");
    }
    if (!f->error.empty()) {
        return Out::Failure(NameOf(*f) + " is broken: " + f->error);
    }
    auto model = std::make_shared<AssemblyModel>(Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies));
    model->Solve();
    auto drive = AssemblyModel::Drive(std::move(model), *f, what, stopAtContact);
    return drive ? Out::Success(std::move(drive)) : Out::Failure(NameOf(*f) + " cannot move, because its parts are grounded");
}

CommandResult DocumentSession::KeepDriven(const ConstraintDrive& drive) {
    return ExecuteTransaction("KeepDriven", [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(drive.FeatureId());
        if (!f) {
            return CommandResult::Failure("KeepDriven", "Constraint not found: '" + drive.FeatureId() + "'");
        }
        for (const auto& [name, value] : drive.Parameters()) {
            f->parameters[name] = value;
            f->formulas.erase(name);
        }
        for (const auto& part : drive.Places()) {
            if (FeatureNode* component = impl_->FindFeature(part.featureId)) {
                component->plane = part.place;
            }
        }
        return impl_->RebuildAllBodies();
    });
}

CommandResult DocumentSession::SetAssemblyValues(const AssemblyValues& values, std::string_view record, std::string text) {
    return ExecuteTransaction("SetAssemblyValues", [&]() -> CommandResult {
        // The values can come from a file, so they reach nothing but constraints and placed parts.
        const auto find = [&](const std::string& id, FeatureType type) {
            FeatureNode* f = impl_->FindFeature(id);
            return f && f->type == type ? f : nullptr;
        };
        for (const auto& [id, own] : values.values) {
            FeatureNode* f = find(id, FeatureType::Constraint);
            if (!f) {
                continue; // It was deleted.
            }
            for (const auto& [name, value] : own) {
                f->parameters[name] = value.number;
                f->formulas.erase(name);
                if (!value.formula.empty()) {
                    f->formulas[name] = value.formula;
                }
            }
            if (auto error = impl_->ApplyFormulas(*f, nullptr); !error.empty()) {
                return CommandResult::Failure("SetAssemblyValues", std::move(error));
            }
        }
        for (const auto& [id, isSuppressed] : values.suppressed) {
            if (FeatureNode* f = find(id, FeatureType::Constraint); f && f->suppressedWith.empty()) {
                f->suppressed = isSuppressed;
            }
        }
        for (const auto& [id, place] : values.places) {
            if (FeatureNode* f = find(id, FeatureType::Component)) {
                f->plane = place;
            }
        }
        impl_->records.insert_or_assign(std::string(record), std::make_shared<const std::string>(std::move(text)));
        return impl_->RebuildAllBodies();
    });
}

AssemblyState DocumentSession::GetAssemblyState() const {
    AssemblyModel model = Impl::ModelOf(impl_->WithoutFailed(), impl_->bodies);
    model.Solve();
    return model.State();
}

} // namespace spark3d::document
