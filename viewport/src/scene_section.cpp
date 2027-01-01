#include "model_scene_impl.hpp"

#include "actor_cut.hpp"
#include "annotation_layer.hpp"
#include "body_cut.hpp"
#include "cloud_layer.hpp"
#include "part_layer.hpp"
#include "section_handle.hpp"
#include "selection_highlight.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <vtkMapper.h>
#include <vtkPolyData.h>
#include <vtkTriangle.h>

#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace spark3d::viewport {

void ModelScene::SetSectionView(const std::optional<SectionView>& view) {
    impl_->section.Set(view);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->CutBody(entry);
        impl_->ApplyDisplayMode(id, entry);
    }
    for (auto* others : {&impl_->preview, &impl_->surroundings}) {
        for (auto& entry : *others) {
            impl_->CutBody(entry);
        }
    }
    const Cut cut = impl_->section.AsCut();
    impl_->highlight->SetCut(cut);
    impl_->annotations->SetCut(cut);
    impl_->clouds->SetCut(cut);
    impl_->coloredParts->SetCut(cut);
    if (impl_->shifted.empty()) {
        return;
    }
    for (auto& [id, entry] : impl_->bodies) {
        if (entry.cutActor) {
            entry.cutActor->SetUserMatrix(entry.shadedActor->GetUserMatrix());
            entry.cutBorder->SetUserMatrix(entry.shadedActor->GetUserMatrix());
        }
    }
}

const std::optional<SectionView>& ModelScene::CurrentSectionView() const noexcept {
    return impl_->section.View();
}

const std::optional<kernel::Plane3>& ModelScene::Section() const noexcept {
    return impl_->section.First();
}

void ModelScene::SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns) {
    const auto box = impl_->ModelBox();
    if (!plane || !box) {
        impl_->handle->Set(std::nullopt, turns, 0.0);
        return;
    }
    // The handle belongs in the middle of the model, wherever the plane has its origin.
    const auto& b = *box;
    const kernel::Vec3 middle{0.5 * (b[0] + b[1]), 0.5 * (b[2] + b[3]), 0.5 * (b[4] + b[5])};
    kernel::Plane3 placed = *plane;
    const auto& [o, n, x] = *plane;
    const double away = (middle.x - o.x) * n.x + (middle.y - o.y) * n.y + (middle.z - o.z) * n.z;
    placed.origin = {middle.x - away * n.x, middle.y - away * n.y, middle.z - away * n.z};
    impl_->handle->Set(placed, turns, 1.1 * std::hypot(b[1] - b[0], b[3] - b[2], b[5] - b[4]));
}

SectionGrip ModelScene::PickSectionHandle(double x, double y) const {
    return impl_->handle->Pick(x, y, 4.0 * impl_->pickRadius);
}

bool ModelScene::SetSectionHandleHover(SectionGrip grip) {
    return impl_->handle->SetHover(grip);
}

std::optional<double> ModelScene::SectionDrag(const kernel::Plane3& start, SectionGrip grip, const std::array<double, 2>& from,
                                              const std::array<double, 2>& to) const {
    return DragOfSection(impl_->renderer, start, grip, from, to);
}

double ModelScene::CutArea(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || !it->second.cutActor) {
        return 0.0;
    }
    auto* cut = vtkPolyData::SafeDownCast(it->second.cutActor->GetMapper()->GetInputDataObject(0, 0));
    double area = 0.0;
    for (vtkIdType i = 0; i < cut->GetNumberOfCells(); ++i) {
        if (auto* triangle = vtkTriangle::SafeDownCast(cut->GetCell(i))) {
            area += triangle->ComputeArea();
        }
    }
    return area;
}

} // namespace spark3d::viewport
