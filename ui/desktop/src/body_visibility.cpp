// Which bodies the 3D view shows, and the color for each part
#include "parameter_dialog.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/document/component.hpp"

#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <array>
#include <map>

namespace spark3d::ui::desktop {

namespace {

/// Neighbors in the list are easy to tell apart. No blue like the one of the selection.
constexpr std::array<std::array<double, 3>, 10> kPartColors{{{0.91, 0.62, 0.35},
                                                            {0.45, 0.71, 0.55},
                                                            {0.72, 0.55, 0.78},
                                                            {0.90, 0.82, 0.45},
                                                            {0.45, 0.72, 0.76},
                                                            {0.85, 0.50, 0.50},
                                                            {0.65, 0.75, 0.40},
                                                            {0.90, 0.64, 0.74},
                                                            {0.66, 0.56, 0.45},
                                                            {0.60, 0.64, 0.70}}};

} // namespace

std::vector<std::string> DesktopWorkspace::SelectedBodies() const {
    std::vector<std::string> bodies;
    for (const auto& item : selectedItems_) {
        if (!item.bodyId.empty() && std::find(bodies.begin(), bodies.end(), item.bodyId) == bodies.end()) {
            bodies.push_back(item.bodyId);
        }
    }
    return bodies;
}

void DesktopWorkspace::SetHiddenBodies(std::set<std::string> bodyIds) {
    hiddenBodies_ = std::move(bodyIds);
    ShowHiddenBodies();
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        MarkHiddenBody(*it);
    }
    if (presentation_) {
        StoreShownView(tr("Changed this view."));
    } else {
        ChangeActiveView([this](auto& view) { view.hiddenBodies = hiddenBodies_; });
    }
}

void DesktopWorkspace::ShowHiddenBodies() {
    if (viewport_) {
        const std::vector<std::string> wanted(hiddenBodies_.begin(), hiddenBodies_.end());
        if (viewport_->HiddenBodies() != wanted) {
            viewport_->SetHiddenBodies(wanted);
        }
    }
}

void DesktopWorkspace::HideBodies(const std::vector<std::string>& bodyIds) {
    if (bodyIds.empty()) {
        Refuse(tr("Select a body to hide first."));
        return;
    }
    auto hidden = hiddenBodies_;
    hidden.insert(bodyIds.begin(), bodyIds.end());
    if (!ParameterDialog::Current()) {
        Select({}); // What cannot be seen should not be changed by the next command.
    }
    SetHiddenBodies(std::move(hidden));
    emit StatusMessage(tr("Hidden: %n body(s). Show All brings everything back.", nullptr, static_cast<int>(bodyIds.size())));
}

void DesktopWorkspace::IsolateBodies(const std::vector<std::string>& bodyIds) {
    if (bodyIds.empty()) {
        Refuse(tr("Select the bodies to keep first."));
        return;
    }
    std::set<std::string> hidden;
    for (const auto& body : session_.ListBodies()) {
        if (std::find(bodyIds.begin(), bodyIds.end(), body.id) == bodyIds.end()) {
            hidden.insert(body.id);
        }
    }
    SetHiddenBodies(std::move(hidden));
    if (viewport_) {
        viewport_->FitAll();
    }
    emit StatusMessage(tr("Only the selection is shown. Show All brings everything back."));
}

void DesktopWorkspace::ShowBody(const std::string& bodyId) {
    auto hidden = hiddenBodies_;
    hidden.erase(bodyId);
    SetHiddenBodies(std::move(hidden));
}

void DesktopWorkspace::TogglePartColors() {
    partColors_ = !partColors_;
    ShowBodyLooks();
    emit StatusMessage(partColors_ ? tr("Every part has a color of its own. Copies of a part share one.")
                                   : tr("The parts look like their material again."));
}

std::vector<viewport::BodyLook> DesktopWorkspace::PartColors() const {
    const auto features = session_.ListFeatures();
    std::map<std::string, std::size_t> numbers;
    std::vector<viewport::BodyLook> looks;
    for (const auto& body : session_.ListBodies()) {
        const auto* component = document::ComponentOfBody(features, body.id).component;
        const std::string part = component ? component->componentFile + "\n" + component->componentConfiguration : body.id;
        const std::size_t number = numbers.try_emplace(part, numbers.size()).first->second;
        looks.push_back({body.id, {}, kPartColors[number % kPartColors.size()]});
    }
    return looks;
}

bool DesktopWorkspace::RunVisibilityCommand(const std::string& id) {
    if (id == "view.hide") {
        HideBodies(SelectedBodies());
    } else if (id == "view.isolate") {
        IsolateBodies(SelectedBodies());
    } else if (id == "view.show_all") {
        SetHiddenBodies({});
        emit StatusMessage(tr("Every body is shown."));
    } else if (id == "view.part_colors") {
        TogglePartColors();
    } else if (id == "view.freedom") {
        OnShowFreedom();
    } else {
        return false;
    }
    return true;
}

} // namespace spark3d::ui::desktop
