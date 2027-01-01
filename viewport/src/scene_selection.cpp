#include "model_scene_impl.hpp"

#include "scene_picker.hpp"
#include "selection_highlight.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::viewport {

bool ModelScene::Impl::Follow(SelectionInfo& item, bool bodyRebuilt) const {
    if (item.kind == SelectionKind::Area) {
        return areas->FaceOf(item) != nullptr;
    }
    if (item.kind == SelectionKind::Sketch) {
        return DrawnSketch(item.bodyId) != nullptr;
    }
    const auto it = bodies.find(item.bodyId);
    if (it == bodies.end()) {
        return false;
    }
    if (item.kind == SelectionKind::Body) {
        return true;
    }
    if (item.kind == SelectionKind::Vertex) {
        // Nothing says which corner of the new shape it is.
        return !bodyRebuilt && item.occtIndex >= 0 && item.occtIndex < it->second.vertexMap.Extent();
    }
    if (item.subId.empty()) {
        return !bodyRebuilt;
    }
    const auto follow = [&item](const auto& refs) {
        const auto ref = std::find_if(refs.begin(), refs.end(), [&item](const auto& r) {
            return r.id == item.subId && r.currentIndex >= 0;
        });
        if (ref != refs.end()) {
            item.occtIndex = ref->currentIndex;
        }
        return ref != refs.end();
    };
    return item.kind == SelectionKind::Face ? follow(it->second.faceRefs) : follow(it->second.edgeRefs);
}

void ModelScene::Impl::Select(std::vector<SelectionInfo> wanted) {
    items = std::move(wanted);
    std::erase_if(items, [](const auto& item) { return item.kind == SelectionKind::None; });
    selection = items.empty() ? SelectionInfo{} : items.back();
}

void ModelScene::Impl::UpdateHighlightForSelection() {
    highlight->ShowSelected(items);
}

void ModelScene::Impl::UpdateHover() {
    const bool selected = std::find(items.begin(), items.end(), hover) != items.end();
    highlight->ShowHover(selected ? std::vector<SelectionInfo>{} : std::vector{hover});
}

bool ModelScene::Impl::DropLostSketches() {
    const auto isSketch = [](const SelectionInfo& item) { return item.kind == SelectionKind::Sketch; };
    const bool hadAny = isSketch(hover) || std::any_of(items.begin(), items.end(), isSketch);
    auto kept = items;
    std::erase_if(kept, [&](const SelectionInfo& item) { return isSketch(item) && !DrawnSketch(item.bodyId); });
    const bool changed = kept.size() != items.size();
    if (changed) {
        Select(std::move(kept));
    }
    if (hadAny) {
        if (isSketch(hover) && !DrawnSketch(hover.bodyId)) {
            hover = {};
        }
        UpdateHighlightForSelection(); // Their lines may have moved.
        UpdateHover();
    }
    return changed;
}

void ModelScene::SetPickRadius(double pixels) {
    impl_->picker->SetRadius(pixels);
}

SelectionInfo ModelScene::Pick(double x, double y) {
    return Pick(x, y, impl_->filter);
}

SelectionInfo ModelScene::Pick(double x, double y, SelectionFilter filter) {
    return impl_->picker->Pick(x, y, filter);
}

std::vector<SelectionInfo> ModelScene::ItemsUnder(double x, double y, SelectionFilter filter) {
    return impl_->picker->Under(x, y, filter);
}

std::vector<SelectionInfo> ModelScene::ItemsInWindow(double x0, double y0, double x1, double y1, bool touching,
                                                     SelectionFilter filter) {
    return impl_->picker->InWindow({std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)}, touching, filter);
}

std::optional<kernel::Vec3> ModelScene::VertexPoint(const SelectionInfo& item) const {
    const auto at = impl_->CornerPoint(item);
    return at ? std::optional(kernel::Vec3{(*at)[0], (*at)[1], (*at)[2]}) : std::nullopt;
}

void ModelScene::SetSelection(const SelectionInfo& selection) {
    SetSelectedItems({selection});
}

void ModelScene::ToggleSelection(const SelectionInfo& item) {
    if (item.kind != SelectionKind::None) {
        SetSelectedItems(Toggled(impl_->items, item));
    }
}

void ModelScene::SetSelectedItems(const std::vector<SelectionInfo>& items) {
    impl_->Select(items);
    impl_->UpdateHighlightForSelection();
    impl_->UpdateHover();
}

const std::vector<SelectionInfo>& ModelScene::SelectedItems() const noexcept {
    return impl_->items;
}

void ModelScene::SetSelectionFilter(SelectionFilter filter) {
    impl_->filter = filter;
}

SelectionFilter ModelScene::CurrentSelectionFilter() const noexcept {
    return impl_->filter;
}

bool ModelScene::SetHover(const SelectionInfo& item) {
    if (impl_->hover == item) {
        return false;
    }
    impl_->hover = item;
    impl_->UpdateHover();
    return true;
}

const SelectionInfo& ModelScene::Hover() const noexcept {
    return impl_->hover;
}

const SelectionInfo& ModelScene::Selection() const noexcept {
    return impl_->selection;
}

} // namespace spark3d::viewport
