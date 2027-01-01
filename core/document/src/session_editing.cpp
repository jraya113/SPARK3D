#include "document_session_impl.hpp"

#include "face_edit_operations.hpp"
#include "feature_operations.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/space_curves.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

kernel::Result<FeaturePreview> DocumentSession::Impl::PreviewConstraint(const FeatureNode& constraint) const {
    using Out = kernel::Result<FeaturePreview>;
    auto active = WithoutFailed();
    active.push_back(constraint);
    active.back().rolledBack = false;
    AssemblyModel model = ModelOf(active, bodies);
    model.Solve();
    if (const auto errors = model.Errors(); errors.contains(constraint.id)) {
        return Out::Failure(errors.at(constraint.id));
    }
    FeaturePreview preview;
    for (const auto& part : model.Moved()) {
        const auto placed = kernel::PlaceCopy(FindFeature(part.featureId)->component->shape, part.place);
        if (!placed) {
            return Out::Failure(placed.error);
        }
        preview.bodies.push_back({part.bodyId, placed.value});
    }
    return Out::Success(std::move(preview));
}

CommandResult DocumentSession::BeginFeatureEdit(std::string_view featureId) {
    const std::string name = "BeginFeatureEdit";
    if (impl_->inTransaction || impl_->unedited) {
        return CommandResult::Failure(name, "Finish the current command first", false);
    }
    if (!impl_->onlyRecord.empty()) {
        return CommandResult::Failure(name, kModelIsElsewhere, false);
    }
    const auto edited = impl_->Locate(featureId);
    if (edited == impl_->features.end()) {
        return CommandResult::Failure(name, "Feature not found: '" + std::string(featureId) + "'", false);
    }
    if (edited->suppressed || edited->rolledBack) {
        return CommandResult::Failure(
            name, NameOf(*edited) + (edited->suppressed ? " is suppressed. Unsuppress it first"
                                                        : " lies after the end of the part. Move the end first"),
            false);
    }
    DocumentSnapshot whole = impl_->Capture();
    // The faces of a form are what its edits start from, so the form itself stays.
    for (auto it = edited->type == FeatureType::Freeform ? std::next(edited) : edited; it != impl_->features.end(); ++it) {
        it->rolledBack = true;
    }
    try {
        auto result = impl_->RebuildAllBodies(LaterFailures::Keep);
        result.commandName = name;
        impl_->unedited = std::move(whole);
        impl_->editedFeatureId = std::string(featureId);
        return result;
    } catch (const std::exception& ex) {
        impl_->Restore(whole);
        return CommandResult::Failure(name, ex.what());
    }
}

void DocumentSession::EndFeatureEdit() {
    if (impl_->unedited) {
        impl_->Restore(*impl_->unedited);
        impl_->unedited.reset();
        impl_->editedFeatureId.clear();
    }
}

std::string DocumentSession::EditedFeatureId() const {
    return impl_->editedFeatureId;
}

kernel::Result<FeaturePreview> DocumentSession::PreviewFeature(const FeatureNode& feature) const {
    using Out = kernel::Result<FeaturePreview>;
    const FeatureNode* current = feature.id.empty() ? nullptr : impl_->FindFeature(feature.id);
    if (current && feature.id != impl_->editedFeatureId) {
        return Out::Failure("Only a new feature or the one being edited has a preview");
    }
    try {
        FeatureNode probe = current ? impl_->Prepared(feature, *current) : impl_->Prepared(feature);
        probe.suppressed = false;
        if (auto error = UnknownParameterError(probe); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        if (auto error = impl_->ApplyFormulas(probe); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        if (probe.type == FeatureType::Constraint) {
            return impl_->PreviewConstraint(probe);
        }
        std::vector<BodyRecord> bodies = impl_->bodies;
        if (current && !current->rolledBack) { // See BeginFeatureEdit
            std::erase_if(bodies, [&](const auto& body) { return body.id == current->outputBodyId; });
        }
        for (auto& body : bodies) {
            if (probe.type == FeatureType::MoldedElement && body.id == probe.targetBodyId && body.molded) {
                body.shape = body.molded->made; // It goes in front of the features that finish the part.
            }
        }
        std::vector<ToolStep> steps;
        const auto result = impl_->EvaluateFeature(probe, bodies, &steps);
        if (!result.ok) {
            return Out::Failure(result.error);
        }
        if (auto error = WhyFacesStay(probe, bodies); !error.empty()) {
            return Out::Failure(std::move(error));
        }
        FeaturePreview preview;
        for (auto& step : steps) {
            preview.changes.push_back({step.op, std::move(step.tool)});
        }
        if (probe.type == FeatureType::JointOrigin) {
            preview.jointOrigin = probe.plane;
        }
        preview.type = probe.type;
        if (IsWorkFeature(probe.type)) {
            preview.place = probe.plane;
        }
        if (probe.type == FeatureType::Sketch3D) {
            preview.lines = kernel::SampleEdges(probe.curves);
        }
        for (const auto& body : bodies) {
            const BodyRecord* before = impl_->FindBody(body.id);
            if (!before || before->shape.Impl() != body.shape.Impl()) {
                preview.bodies.push_back({body.id, body.shape});
            }
        }
        for (const auto& body : impl_->bodies) {
            if (std::none_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == body.id; })) {
                preview.removedBodyIds.push_back(body.id);
            }
        }
        return Out::Success(std::move(preview));
    } catch (const std::exception& ex) {
        return Out::Failure(ex.what());
    }
}

CommandResult DocumentSession::SetSketch(std::string_view featureId, const SketchData& sketch) {
    return ExecuteTransaction("SetSketch:" + std::string(featureId), [&]() -> CommandResult {
        FeatureNode* f = impl_->FindFeature(featureId);
        if (!f || f->type != FeatureType::Sketch) {
            return CommandResult::Failure("SetSketch", "Sketch not found: '" + std::string(featureId) + "'");
        }
        if (IsDerived(*f)) {
            return CommandResult::Failure("SetSketch", NameOf(*f) + " comes from another file. Change it there");
        }
        f->sketch = std::make_shared<const SketchData>(sketch);
        if (auto error = impl_->ApplyFormulas(*f); !error.empty()) {
            return CommandResult::Failure("SetSketch", std::move(error));
        }
        return impl_->RebuildAllBodies();
    });
}

kernel::Result<kernel::Plane3> DocumentSession::PlaneForSketch(const FeatureNode& sketch) const {
    FeatureNode probe = sketch;
    probe.type = FeatureType::Sketch;
    probe.sketch = std::make_shared<const SketchData>();
    const auto result = impl_->EvaluateFeature(probe, impl_->bodies); // A sketch changes no body.
    return result.ok ? kernel::Result<kernel::Plane3>::Success(probe.plane)
                     : kernel::Result<kernel::Plane3>::Failure(result.error);
}

CommandResult DocumentSession::PushPullFace(
    std::string_view bodyId,
    std::string_view faceId,
    double offsetDistance) {
    FeatureNode f;
    f.type = FeatureType::PushPullFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["offset"] = offsetDistance;
    return AddFeature(f);
}

CommandResult DocumentSession::FilletEdges(
    std::string_view bodyId,
    const std::vector<std::string>& edgeIds,
    double radius) {
    FeatureNode f;
    f.type = FeatureType::Fillet;
    f.targetBodyId = std::string(bodyId);
    f.targetEdgeIds = edgeIds;
    f.parameters["radius"] = radius;
    return AddFeature(f);
}

CommandResult DocumentSession::ChamferEdges(
    std::string_view bodyId,
    const std::vector<std::string>& edgeIds,
    double distance) {
    FeatureNode f;
    f.type = FeatureType::Chamfer;
    f.targetBodyId = std::string(bodyId);
    f.targetEdgeIds = edgeIds;
    f.parameters["distance"] = distance;
    return AddFeature(f);
}

CommandResult DocumentSession::OffsetFace(
    std::string_view bodyId,
    std::string_view faceId,
    double offsetDistance) {
    FeatureNode f;
    f.type = FeatureType::OffsetFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["offset"] = offsetDistance;
    return AddFeature(f);
}

CommandResult DocumentSession::MoveFace(
    std::string_view bodyId,
    std::string_view faceId,
    const kernel::Vec3& translation) {
    FeatureNode f;
    f.type = FeatureType::MoveFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.parameters["dx"] = translation.x;
    f.parameters["dy"] = translation.y;
    f.parameters["dz"] = translation.z;
    return AddFeature(f);
}

CommandResult DocumentSession::RotateFace(
    std::string_view bodyId,
    std::string_view faceId,
    const kernel::Axis3& axis,
    double angleDegrees) {
    FeatureNode f;
    f.type = FeatureType::RotateFace;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceId = std::string(faceId);
    f.origin = axis.origin;
    f.direction = axis.direction;
    f.parameters["angleDeg"] = angleDegrees;
    return AddFeature(f);
}

CommandResult DocumentSession::DeleteFacesAndHeal(
    std::string_view bodyId,
    const std::vector<std::string>& faceIds) {
    FeatureNode f;
    f.type = FeatureType::DeleteFaces;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceIds = faceIds;
    return AddFeature(f);
}

CommandResult DocumentSession::ShellBody(
    std::string_view bodyId,
    const std::vector<std::string>& openFaceIds,
    double thickness) {
    FeatureNode f;
    f.type = FeatureType::Shell;
    f.targetBodyId = std::string(bodyId);
    f.targetFaceIds = openFaceIds;
    f.parameters["thickness"] = thickness;
    return AddFeature(f);
}

} // namespace spark3d::document
