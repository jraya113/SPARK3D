// What the user selects in the 3D view.
#include "spark3d/viewport/viewport_widget.hpp"

#include "part_window.hpp"
#include "viewport_widget_parts.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

SelectionInfo ViewportWidget::PickAtPixel(int x, int y) {
    const SelectionInfo result = ItemAt(x, y, impl_->scene->CurrentSelectionFilter());
    if (impl_->mouseStyle == MouseStyle::Cad && (impl_->annotationsPickable || impl_->datumsPickable)) {
        const QPointF at = ToFramebuffer({static_cast<double>(x), static_cast<double>(y)});
        if (const std::string datum = impl_->scene->PickDatum(at.x(), at.y(), result); !datum.empty()) {
            PickDatum(datum);
            return {};
        }
    }
    NoteClick(QPointF(x, y));
    SetSelection(result);
    if (result.kind == SelectionKind::None) {
        ClickColoredPart(x, y);
    }
    return result;
}

void ViewportWidget::NoteClick(const QPointF& at) {
    const QPointF pixel = ToFramebuffer(at);
    const auto hit = impl_->scene->BodyPointAt(pixel.x(), pixel.y());
    impl_->clicked = hit ? std::optional(hit->second) : std::nullopt;
}

std::optional<kernel::Vec3> ViewportWidget::ClickedPoint() const {
    return impl_->clicked;
}

void ViewportWidget::SetPickRadius(double pixels) {
    impl_->pickRadius = pixels;
}

void ViewportWidget::UpdatePickRadius() {
    impl_->scene->SetPickRadius(impl_->pickRadius * devicePixelRatioF());
}

void ViewportWidget::PrepareToPick() {
    SizePicture();
    UpdatePickRadius();
}

SelectionInfo ViewportWidget::ItemAt(double x, double y, SelectionFilter filter) {
    if (height() <= 0) {
        return SelectionInfo{};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->Pick(at.x(), at.y(), filter);
}

std::vector<SelectionInfo> ViewportWidget::ItemsUnder(double x, double y, SelectionFilter filter) {
    if (height() <= 0) {
        return {};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->ItemsUnder(at.x(), at.y(), filter);
}

std::optional<kernel::Vec3> ViewportWidget::VertexPoint(const SelectionInfo& item) const {
    return impl_->scene->VertexPoint(item);
}

void ViewportWidget::Preselect(const SelectionInfo& item) {
    impl_->hoverTimer->stop();
    impl_->preselected = item.kind != SelectionKind::None;
    const bool other = impl_->scene->SetDatumHover({});
    if (impl_->scene->SetHover(item) || other) {
        RefreshView();
    }
}

const SelectionInfo& ViewportWidget::OutlinedItem() const noexcept {
    return impl_->scene->Hover();
}

void ViewportWidget::SetWindowSelect(bool on) {
    impl_->windowSelect = on;
    if (!on) {
        CancelWindow();
    }
}

bool ViewportWidget::WindowSelect() const noexcept {
    return impl_->windowSelect;
}

void ViewportWidget::SetBodiesDraggable(bool on) {
    impl_->bodiesDraggable = on;
}

bool ViewportWidget::BodiesDraggable() const noexcept {
    return impl_->bodiesDraggable;
}

bool ViewportWidget::IsSelectingWithWindow() const noexcept {
    return impl_->windowing;
}

void ViewportWidget::ShowWindow(const QPointF& to) {
    if (!impl_->selectBox) {
        impl_->selectBox = new SelectionBox(this);
    }
    if (!impl_->selectBox->isVisible()) {
        Preselect({}); // What was under the mouse at the start is not chosen.
    }
    impl_->selectBox->SetTouching(to.x() < impl_->pressPos.x());
    impl_->selectBox->setGeometry(QRectF(impl_->pressPos, to).normalized().toRect());
    impl_->selectBox->show();
    impl_->selectBox->raise();
}

void ViewportWidget::CancelWindow() {
    impl_->windowing = false;
    if (impl_->selectBox) {
        impl_->selectBox->hide();
    }
}

void ViewportWidget::SelectInWindow(const QPointF& to, bool add) {
    CancelWindow();
    if ((to.toPoint() - impl_->pressPos).manhattanLength() < 5) {
        return; // Back where it began: the user thought better of it.
    }
    PrepareToPick();
    const QPointF from = ToFramebuffer(impl_->pressPos);
    const QPointF at = ToFramebuffer(to);
    const bool touching = to.x() < impl_->pressPos.x();
    std::vector<SelectionInfo> picked =
        impl_->scene->ItemsInWindow(from.x(), from.y(), at.x(), at.y(), touching, impl_->scene->CurrentSelectionFilter());
    if (picked.empty() && impl_->coloredParts) {
        const QPointF start = impl_->pressPos;
        emit ColoredPartsInWindow(PartsInWindow(*impl_->coloredParts, CaptureCameraState(), width(), height(), {{start.x(), start.y()}, {to.x(), to.y()}, touching}, Section()), add);
    }
    if (add) {
        // What is selected already stays selected.
        std::vector<SelectionInfo> all = impl_->scene->SelectedItems();
        for (auto& item : picked) {
            if (std::find(all.begin(), all.end(), item) == all.end()) {
                all.push_back(std::move(item));
            }
        }
        picked = std::move(all);
    }
    SetSelectedItems(picked);
}

void ViewportWidget::ClickItem(const SelectionInfo& item) {
    if (impl_->clicksAdd) {
        ToggleSelection(item);
    } else {
        SetSelection(item);
    }
}

void ViewportWidget::SetChoosingPlane(bool on) {
    impl_->scene->SetChoosingPlane(on);
    impl_->scene->SetDatumHover({});
    RefreshView();
}

void ViewportWidget::SetDatumsVisible(bool on) {
    if (on != DatumsVisible()) {
        impl_->scene->SetDatumsVisible(on);
        RefreshView();
    }
}

bool ViewportWidget::DatumsVisible() const noexcept {
    return impl_->scene->DatumsVisible();
}

void ViewportWidget::SelectDatum(const std::string& id) {
    if (!id.empty()) {
        SetSelection({});
    }
    impl_->scene->SelectDatum(id);
    RefreshView();
}

void ViewportWidget::PickDatum(const std::string& id) {
    SelectDatum(id);
    emit DatumPicked(id);
}

const std::string& ViewportWidget::SelectedDatum() const noexcept {
    return impl_->scene->SelectedDatum();
}

std::string ViewportWidget::DatumAt(double x, double y, const SelectionInfo& item) {
    if (height() <= 0) {
        return {};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->PickDatum(at.x(), at.y(), item);
}

bool ViewportWidget::IsDatumDrawn(const std::string& id) const {
    return impl_->scene->IsDatumDrawn(id);
}

void ViewportWidget::SetSelection(const SelectionInfo& selection) {
    impl_->scene->SelectDatum({});
    impl_->scene->SetSelection(selection);
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

void ViewportWidget::ClearSelection() {
    SetSelection(SelectionInfo{});
}

const SelectionInfo& ViewportWidget::CurrentSelection() const noexcept {
    return impl_->scene->Selection();
}

void ViewportWidget::ToggleSelection(const SelectionInfo& item) {
    impl_->scene->SelectDatum({});
    if (impl_->clicksAddAnything && item.kind != SelectionKind::None) {
        auto items = impl_->scene->SelectedItems();
        if (std::erase(items, item) == 0) {
            if (impl_->clicksAddOneBody) {
                std::erase_if(items, [&item](const auto& other) { return other.bodyId != item.bodyId; });
            }
            items.push_back(item);
        }
        impl_->scene->SetSelectedItems(items);
    } else {
        impl_->scene->ToggleSelection(item);
    }
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

void ViewportWidget::SetSelectedItems(const std::vector<SelectionInfo>& items) {
    impl_->scene->SelectDatum({});
    impl_->scene->SetSelectedItems(items);
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

const std::vector<SelectionInfo>& ViewportWidget::SelectedItems() const noexcept {
    return impl_->scene->SelectedItems();
}

void ViewportWidget::SetSelectionFilter(SelectionFilter filter) {
    impl_->scene->SetSelectionFilter(filter);
}

SelectionFilter ViewportWidget::CurrentSelectionFilter() const noexcept {
    return impl_->scene->CurrentSelectionFilter();
}

void ViewportWidget::SetAnnotationsPickable(bool on) {
    impl_->annotationsPickable = on;
}

void ViewportWidget::SetDatumsPickable(bool on) {
    impl_->datumsPickable = on;
}

bool ViewportWidget::DatumsPickable() const noexcept {
    return impl_->datumsPickable;
}

void ViewportWidget::SetClicksAdd(bool on, bool anything, bool oneBody) {
    impl_->clicksAdd = on;
    impl_->clicksAddAnything = on && anything;
    impl_->clicksAddOneBody = oneBody;
}

void ViewportWidget::PickUnderPointer(const QPointF& at, bool add) {
    if (ClickPlace(at.x(), at.y())) {
        return;
    }
    if (!add) {
        PickAtPixel(static_cast<int>(at.x()), static_cast<int>(at.y()));
        return;
    }
    const SelectionInfo item = ItemAt(at.x(), at.y(), impl_->scene->CurrentSelectionFilter());
    NoteClick(at);
    if (item.kind == SelectionKind::None) {
        ClickColoredPart(at.x(), at.y(), true);
    }
    ToggleSelection(item);
}

} // namespace spark3d::viewport
