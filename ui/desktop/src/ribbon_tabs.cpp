#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "flat_pattern_tab.hpp"
#include "machining_controller.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "motion_controller.hpp"
#endif
#include "ribbon_builder.hpp"
#include "ribbon_preset_controller.hpp"
#include "rocket_tab.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/ui/shell/program_setup.hpp"
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QComboBox>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <map>
#include <utility>

// Which tabs the ribbon has. As in Autodesk Inventor, a part, an assembly and a presentation each
// have their own, and the special fields of work come from the Environments tab.
namespace spark3d::ui::desktop {

using document::FeatureType;

void DesktopWorkspace::BuildEnvironmentsTab() {
    struct Entry {
        const char* name;
        QString text;
        const char* icon;
        QString tab;
        QString tip;
    };
    const auto open = [this](const Entry& entry) -> QWidget* {
        return MakeLargeButton(this, {QString::fromLatin1(entry.name), entry.text, QString::fromLatin1(entry.icon),
                                      [this, tab = entry.tab]() { SelectRibbonTabByName(tab); }, entry.tip});
    };
    std::vector<QWidget*> simulate{open({"openSimulateButton", tr("Simulate"), "simulate", tr("Simulate"),
                                         tr("Strength, heat, vibration and airflow of the model")})};
#ifdef SPARK3D_HAS_MOTION
    simulate.push_back(open({"openMotionButton", tr("Motion"), "motion-study", tr("Motion"),
                             tr("How the parts of an assembly move under motors, springs and gravity, and what the joints carry")}));
#endif
    std::vector<QWidget*> present{open({"openRenderButton", tr("Render"), "render-picture", tr("Render"),
                                        tr("Makes a picture that looks like a photo")})};
    present.push_back(MakeLargeButton(this, {QStringLiteral("openDrawingButton"), tr("Drawing"), QStringLiteral("drawing"),
                                             [this]() { OnDrawingOfDocument(); }, tr("Opens the drawing of this model, or starts one")}));
    std::vector<QWidget*> fields{open({"openElectronicsButton", tr("Electronics"), "circuit-board", tr("Electronics"),
                                       tr("Circuit boards, controllers, wires and what their circuit does")})};
#ifdef SPARK3D_HAS_AIRCRAFT
    fields.push_back(open({"openAircraftTabButton", tr("Aircraft"), "aircraft-fly", tr("Aircraft"),
                           tr("Wings, drones, their airflow and their flight")}));
#endif
    fields.push_back(open({"openRocketButton", tr("Rocket"), "rocket-flight", tr("Rocket"),
                           tr("Builds a model rocket and estimates its flight")}));
    fields.push_back(MakeLargeButton(this, {QStringLiteral("vehicleButton"), tr("Vehicle"), QStringLiteral("vehicle"),
                                            [this]() { OnShowCalculators(QStringLiteral("vehicle")); },
                                            tr("Calculates the torque, speed, slopes and running time of a vehicle on wheels or tracks")}));
    fields.push_back(open({"openCamButton", tr("CAM"), "mill-setup", tr("CAM"),
                           tr("Programs for milling machines, routers, laser and plasma cutters")}));
#ifdef SPARK3D_HAS_BUILDINGS
    fields.push_back(open({"openBuildingTabButton", tr("Building"), "building", tr("Building"),
                           tr("Plans a building with walls, floors and ducts, and exchanges it as IFC")}));
#endif
    environmentsTabIndex_ = ribbon_->addTab(
        MakeRibbonTab(ribbon_, {{tr("Begin"), simulate}, {tr("Present"), present}, {tr("Fields of Work"), fields}}), tr("Environments"));
}

void DesktopWorkspace::SortTabs() {
    const bool buildingsFirst = shell::CurrentSetup().buildingsFirst;
    const std::map<QString, TabUse> uses{
        {tr("3D Model"), TabUse::Model},        {tr("Sketch"), TabUse::Sketch},           {tr("Sheet Metal"), TabUse::Part},
        {tr("Assemble"), TabUse::Assembly},     {tr("Design"), TabUse::Model},            {tr("Rocket"), TabUse::Environment},
        {tr("Inspect"), TabUse::Always},        {tr("Tools"), TabUse::Tools},             {tr("Manage"), TabUse::Model},
        {tr("View"), TabUse::Always},           {tr("Simulate"), TabUse::Environment},    {tr("Electronics"), TabUse::Environment},
        {tr("Aircraft"), TabUse::Environment},  {tr("Render"), TabUse::Environment},      {tr("Presentation"), TabUse::Presentation},
        {tr("Environments"), TabUse::Model},    {tr("CAM"), TabUse::Environment},    {tr("Motion"), TabUse::Environment},    {tr("Building"), buildingsFirst ? TabUse::Model : TabUse::Environment},    {tr("Spark Vault"), TabUse::Always},
        {tr("Addons"), TabUse::Tools}, // As in SolidWorks, add-ons are also there when nothing is open.
    };
    for (int i = 0; i < ribbon_->count(); ++i) {
        const auto use = uses.find(ribbon_->tabText(i));
        // Two tabs are called Annotate, and that of the drawing has another name while it is open.
        tabUses_.push_back(i == drawingTabIndex_          ? TabUse::Environment
                           : i == sheetAnnotateTabIndex_  ? TabUse::Sheet
                           : i == modelAnnotateTabIndex_  ? TabUse::Model
                           : use == uses.end()            ? TabUse::Always
                                                          : use->second);
        auto* page = dynamic_cast<RibbonPage*>(ribbon_->widget(i));
        if (!page) {
            continue;
        }
        const TabUse kind = tabUses_.back();
        if (kind == TabUse::Environment) {
            page->AddLastPanel({tr("Exit"),
                                {MakeLargeButton(this, {QString::fromLatin1(kFinishEnvironment), tr("Finish"), QStringLiteral("finish-sketch"),
                                                        [this, i]() { CloseEnvironment(i); }, tr("Closes this tab and shows the model")})},
                                true});
        }
        if (kind != TabUse::Sketch && ribbon_->tabText(i) != tr("View") && kind != TabUse::Tools) {
            // As in Autodesk Inventor, a command of the model finishes the sketch and uses it.
            page->SetGuard([this]() { return !inSketch_ || OnFinishSketch(); });
        }
    }
    std::vector<int> mayHide;
    for (int i = 0; i < ribbon_->count(); ++i) {
        const TabUse use = tabUses_[static_cast<std::size_t>(i)];
        if (use != TabUse::Environment && use != TabUse::Presentation && use != TabUse::Sheet) { // Those were asked for.
            mayHide.push_back(i);
        }
    }
    auto* presets = new RibbonPresetController(*ribbon_, std::move(mayHide), *findChild<QToolButton*>(QStringLiteral("workspaceButton")));
    connect(presets, &RibbonPresetController::Changed, this, &DesktopWorkspace::ShowUsableTabs);
}

bool DesktopWorkspace::IsAssembly() const {
    if (isAssembly_) {
        return true;
    }
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(), [](const auto& f) { return f.type == FeatureType::Component; });
}

bool DesktopWorkspace::HasContentsFor(int tab) const {
    if (tab == drawingTabIndex_) {
        return drawingStarted_;
    }
    if (tab == aircraftTabIndex_) {
        return !aircraftData_.empty();
    }
    if (tab == rocket_->Index()) {
        const auto features = session_.ListFeatures();
        return std::any_of(features.begin(), features.end(),
                           [](const auto& f) { return f.type >= FeatureType::RocketNose && f.type <= FeatureType::RocketLoad; });
    }
    if (const auto* cam = MachiningController::Of(*this); cam && tab == cam->Index()) {
        return cam->HasSetups();
    }
#ifdef SPARK3D_HAS_MOTION
    if (const auto* motion = MotionController::Of(*this); motion && tab == motion->Index()) {
        return motion->HasStudies();
    }
#endif
#ifdef SPARK3D_HAS_BUILDINGS
    if (auto* building = BuildingController::Of(*this); building && tab == building->Index()) {
        return building->Building() != nullptr;
    }
#endif
    return ribbon_->tabText(tab) == tr("Electronics") && (device_ || !wiring_.empty());
}

bool DesktopWorkspace::ShowsTab(int tab) const {
    const bool model = !presentation_;
    if (const auto* flat = FlatPatternTab::Of(*ribbon_); tab == flat->Index()) {
        return flat->IsOpen();
    }
    if (drawingFile_ && !atHome_) {
        const auto use = tabUses_[static_cast<std::size_t>(tab)];
        return tab == drawingTabIndex_ || use == TabUse::Sheet || use == TabUse::Tools || (use == TabUse::Always && ribbon_->tabText(tab) != tr("Inspect"));
    }
    if (atHome_) {
        // The vault is where models come from, so it needs none to be open.
        return tab == pdmTabIndex_ || tabUses_[static_cast<std::size_t>(tab)] == TabUse::Tools;
    }
    if (!RibbonPresetController::Of(*ribbon_)->ShowsTab(tab)) {
        return false;
    }
    switch (tabUses_[static_cast<std::size_t>(tab)]) {
    case TabUse::Always:
    case TabUse::Tools: return true;
    case TabUse::Model: return model && !(tab == modelAnnotateTabIndex_ && drawingShown_); // That of the sheet has the same name.
    case TabUse::Part: return model && !IsAssembly();
    case TabUse::Assembly: return model && IsAssembly();
    case TabUse::Presentation: return !model;
    case TabUse::Sketch: return inSketch_;
    case TabUse::Sheet: return drawingShown_;
    case TabUse::Environment:
        // A presentation is there to be drawn and rendered.
        return openEnvironments_.contains(tab) || (presentation_ && (tab == drawingTabIndex_ || tab == renderTabIndex_)) || HasContentsFor(tab);
    }
    return true;
}

int DesktopWorkspace::FirstTab() const {
    if (drawingFile_) {
        return drawingTabIndex_;
    }
    if (!presentation_ && !IsAssembly()) {
        const QString first = RibbonPresetController::Of(*ribbon_)->FirstPartTab();
        for (int i = 0; i < ribbon_->count(); ++i) {
            if (ribbon_->tabText(i) == first) {
                return i;
            }
        }
    }
    const TabUse wanted = presentation_ ? TabUse::Presentation : IsAssembly() ? TabUse::Assembly : TabUse::Model;
    const auto found = std::find(tabUses_.begin(), tabUses_.end(), wanted);
    return found == tabUses_.end() ? 0 : static_cast<int>(found - tabUses_.begin());
}

void DesktopWorkspace::ShowUsableTabs() {
    if (tabUses_.empty()) {
        return; // The window is still being built.
    }
    const bool all = !presentation_ && !drawingFile_;
    materialCombo_->setEnabled(all);
    appearanceCombo_->setEnabled(all);
    if (viewport_) {
        viewport_->SetDatumsVisible(all && !inSketch_); // Axes and work planes are for building the model.
    }
    // A part that comes after a drawing shows its model, and not the empty sheet of its own.
    const bool leftDrawing = std::exchange(ribbonOfDrawingFile_, drawingFile_ != nullptr) && !drawingFile_;
    if (!atHome_ && (!ShowsTab(ribbon_->currentIndex()) || (leftDrawing && IsSheetTab(ribbon_->currentIndex())))) {
        GoToTab(FirstTab());
    }
    // The tab can stay the same while another kind of document comes.
    if (const bool isSheet = IsSheetTab(ribbon_->currentIndex()); drawingFile_ ? isSheet && !drawingShown_ : drawingShown_ && !isSheet) {
        ShowDrawing(isSheet);
    }
    if (auto* finish = ribbon_->widget(drawingTabIndex_)->findChild<QToolButton*>(QString::fromLatin1(kFinishEnvironment))) {
        finish->setVisible(!drawingFile_);
    }
    // New ones first, because Qt opens another tab by itself when the last one goes.
    for (const bool shows : {true, false}) {
        for (int i = 0; i < ribbon_->count(); ++i) {
            if (ShowsTab(i) == shows && ribbon_->isTabVisible(i) != shows) {
                ribbon_->setTabVisible(i, shows);
            }
        }
    }
}

bool DesktopWorkspace::IsSheetTab(int tab) const {
    // In a drawing file there is nothing else to show.
    return tab == drawingTabIndex_ || tab == sheetAnnotateTabIndex_ || (drawingFile_ && tab != pdmTabIndex_);
}

void DesktopWorkspace::GoToTab(int tab) {
    if (tab == FirstTab()) {
        OpenEnvironment(tab); // Parts of some workspaces begin in one.
    }
    ribbon_->setTabVisible(tab, true);
    ribbon_->setCurrentIndex(tab);
}

void DesktopWorkspace::OpenEnvironment(int tab) {
    if (tab >= 0 && !tabUses_.empty() && tabUses_[static_cast<std::size_t>(tab)] == TabUse::Environment && openEnvironments_.insert(tab).second) {
        ribbon_->setTabVisible(tab, true);
    }
}

void DesktopWorkspace::CloseEnvironment(int tab) {
    openEnvironments_.erase(tab);
    if (ribbon_->currentIndex() == tab || (tab == drawingTabIndex_ && drawingShown_)) {
        const int first = FirstTab();
        const auto model = std::ranges::find(tabUses_, TabUse::Model) - tabUses_.begin();
        GoToTab(first == tab ? static_cast<int>(model) : first);
    }
    ShowUsableTabs();
    emit StatusMessage(tr("Closed the tab. Everything in it stays in the document."));
}

} // namespace spark3d::ui::desktop
