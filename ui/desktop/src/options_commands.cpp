// The Tools tab with the options of the program and of the document.
#include "alias_box.hpp"
#include "app_options.hpp"
#include "automatic_saving.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "sketch_canvas.hpp"
#include "spacemouse_input.hpp"
#include "view_cube_controller.hpp"

#include "spark3d/document/document_state.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildToolsTab() {
    const auto large = [this](const char* name, const QString& text, const char* icon, auto run, const QString& tip) -> QWidget* {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon), run, tip});
    };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Measure"), {MakeLargeButton(this, CommandItem("toolsMeasureButton", tr("Measure"), "tools.measure",
                                                                tr("Distances, angles and radii between what you click")))}},
             {tr("Options"),
              {large("optionsButton", tr("Application\nOptions"), "options", [this]() { OnApplicationOptions(); },
                     tr("What you prefer in every document")),
               large("documentSettingsButton", tr("Document\nSettings"), "document-settings", [this]() { OnDocumentSettings(); },
                     tr("Units, material and drawing standard of this document")),
               large("customizeButton", tr("Customize"), "customize", [this]() { OnCustomize(0); },
                     tr("Own keys, an own ribbon panel and own right-click menus")),
               large("shortcutsButton", tr("Shortcuts"), "shortcuts", [this]() { OnCustomize(1); }, tr("Lists and changes the keys of all commands"))}},
             {tr("Devices"),
              {large("spaceMouseButton", tr("SpaceMouse"), "spacemouse", [this]() { spaceMouse_->OnShowSpaceMouseSettings(); },
                     tr("Settings of a 3Dconnexion device"))}}}),
        tr("Tools"));
}

const AppOptions& DesktopWorkspace::Options() const {
    if (!options_) {
        options_ = std::make_shared<AppOptions>(LoadAppOptions());
    }
    return *options_;
}

void DesktopWorkspace::OnApplicationOptions() {
    options_.reset(); // The View tab changes some of them too.
    AppOptions options = Options();
    options.view = viewCube_->Options();
    options.style = CurrentStyle();
    OptionsWindow window(options, StyleNames(), [this](const AppOptions& chosen) { ApplyOptions(chosen); }, this);
    window.exec();
}

void DesktopWorkspace::ApplyOptions(const AppOptions& options) {
    const AppOptions before = Options();
    SaveAppOptions(options);
    options_ = std::make_shared<AppOptions>(options);
    if (options.theme != before.theme) {
        ApplyTheme(options.theme);
    }
    if (options.style != CurrentStyle()) {
        ChooseStyle(options.style);
    }
    if (options.view != viewCube_->Options()) {
        const bool turns = options.view.projection != viewCube_->Options().projection;
        viewCube_->ChangeViewOptions(options.view);
        if (turns) {
            viewCube_->SetProjection(options.view.projection);
        }
    }
    if (auto* button = findChild<QToolButton*>(QStringLiteral("reverseZoomButton"))) {
        button->setChecked(options.reverseZoom);
    }
    UseOptions();
    automaticSaving_->PlanRecovery();
    emit StatusMessage(tr("Changed the options."));
}

void DesktopWorkspace::UseOptions() {
    const auto& options = Options();
    if (aliasBox_) {
        aliasBox_->SetListed(options.listAliases);
        aliasBox_->SetPause(options.aliasPause);
    }
    if (viewport_ && viewport_->parentWidget() == viewportHost_) {
        viewport_->SetReverseZoom(options.reverseZoom);
        viewport_->SetPickRadius(options.pickReach);
    }
    UpdateBodyDrags();
#ifdef SPARK3D_HAS_SKETCH
    if (sketchCanvas_) {
        sketchCanvas_->SetConstraintsShown(options.showConstraints);
        sketchCanvas_->SetFirstSizeScales(options.scaleFirstSize);
    }
#endif
}

void DesktopWorkspace::OnDocumentSettings() {
    ParameterDialog panel(tr("Document Settings"), this);
    auto* unit = panel.AddChoice(QStringLiteral("unit"), tr("Lengths:"), {tr("Millimeters"), tr("Inches")});
    unit->setCurrentIndex(static_cast<int>(Unit()));
    QStringList names;
    for (int i = 0; i < materialCombo_->count() && !materialCombo_->itemText(i).isEmpty(); ++i) {
        names << materialCombo_->itemText(i); // Up to the line above "All Materials..."
    }
    auto* material = panel.AddChoice(QStringLiteral("material"), tr("Material:"), names);
    material->setCurrentIndex(materialCombo_->currentIndex());
    const auto& old = drawing_.Get();
    auto* standard = panel.AddChoice(QStringLiteral("standard"), tr("Drawing standard:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard->setCurrentIndex(static_cast<int>(old.standard));
    if (!panel.Run()) {
        return;
    }
    if (standard->currentIndex() != static_cast<int>(old.standard)) {
        const auto wanted = static_cast<drawing::DimensionStandard>(standard->currentIndex());
        drawing_.Change(tr("Drawing Standard").toStdString(), [wanted](drawing::Drawing& drawing) { drawing.standard = wanted; });
        RefreshDrawing();
        UpdateDocumentTitle();
    }
    if (material->currentIndex() != materialCombo_->currentIndex()) {
        materialCombo_->setCurrentIndex(material->currentIndex());
    }
    if (const auto chosen = static_cast<document::LengthUnit>(unit->currentIndex()); chosen != Unit()) {
        Report(document::SetUnit(session_, chosen), tr("Changed the settings of the document."));
    }
}

} // namespace spark3d::ui::desktop
