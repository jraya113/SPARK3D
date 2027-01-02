#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "workspace_commands.hpp"

#ifdef SPARK3D_HAS_CHAT
#include "chat_controller.hpp"
#endif
#include "document_tiles.hpp"
#include "material_catalog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildManageTab() {
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Material"),
              {MakeLargeButton(this, {QStringLiteral("materialsButton"), tr("Materials"), QStringLiteral("material"),
                                      [this]() { OnShowMaterials(); }, tr("Every material with its physical properties")}),
               MakeLargeButton(this, {QStringLiteral("bodyMaterialButton"), tr("Body\nMaterial"), QStringLiteral("body-material"),
                                      [this]() { OnBodyMaterial(); }, tr("Gives single bodies a material of their own")})}},
             {tr("Units"),
              {MakeLargeButton(this, {QStringLiteral("unitsButton"), tr("Document\nUnits"), QStringLiteral("units"),
                                      [this]() { OnDocumentUnits(); }, tr("Millimeters or inches")})}},
             {tr("Parameters"),
              {MakeLargeButton(this, CommandItem("parametersButton", tr("Parameters"), "doc.parameters", tr("Named values and formulas of the document"))),
               MakeLargeButton(this, {QStringLiteral("linkSheetButton"), tr("Link\nSpreadsheet"), QStringLiteral("parameter-sheet"),
                                      [this]() { OnLinkSheet(); }, tr("Take the parameters from an Excel or CSV file")})}},
             {tr("Configurations"),
              {MakeLargeButton(this, {QStringLiteral("configurationsButton"), tr("Table of\nSizes"), QStringLiteral("configurations"),
                                      [this]() { OnShowConfigurations(); }, tr("Several versions of the part in one document")})}},
             {tr("Layout"),
              {MakeLargeButton(this, CommandItem("makeComponentsButton", tr("Make\nComponents"), "model.make_components",
                                                 tr("Turns the bodies of this part into parts of their own that follow it"))),
               MakeLargeButton(this, CommandItem("imateButton", tr("iMate"), "asm.imate",
                                                 tr("Gives a face or edge of this part a name, so that it connects by itself in assemblies")))}},
             {tr("Saved Features"),
              {MakeLargeButton(this, CommandItem("insertFeatureButton", tr("Insert\nFeature"), "model.insert_feature",
                                                 tr("Puts a boss, pocket or other feature from a file onto this part"))),
               MakeLargeButton(this, CommandItem("saveFeatureButton", tr("Save\nFeature"), "model.save_feature",
                                                 tr("Keeps features in a file, to use them again in other parts")))}},
             {tr("Automation"),
              {
                  MakeLargeButton(this, {QStringLiteral("rulesButton"), tr("Rules"), QStringLiteral("rules"),
                                         [this]() { OnShowRules(); }, tr("Set parameters and switch features by your own rules")}),
                  MakeLargeButton(this, {QStringLiteral("formsButton"), tr("Forms"), QStringLiteral("forms"),
                                         [this]() { OnShowForms(); }, tr("Windows with the values that matter, for people who only use the part")}),
#ifdef SPARK3D_HAS_SCRIPTING
                  MakeLargeButton(this, {QStringLiteral("scriptsButton"), tr("Scripts"), QStringLiteral("script"),
                                         [this]() { OnShowScripts(); }, tr("Build and change the part with your own scripts")}),
#endif
#ifdef SPARK3D_HAS_CHAT
                  MakeLargeButton(this, {QStringLiteral("chatButton"), tr("AI\nChat"), QStringLiteral("ai-chat"),
                                         [this]() { ChatController::Of(*this)->Show(); }, tr("Say what to build or change, and it happens in this window")}),
#endif
#ifdef SPARK3D_HAS_ASSISTANT
                  MakeLargeButton(this, {QStringLiteral("assistantButton"), tr("AI\nAssistant"), QStringLiteral("assistant"),
                                         [this]() { OnShowAssistant(); }, tr("Let an AI assistant build and rebuild parts with you")}),
#endif
#ifdef SPARK3D_HAS_VOICE
                  MakeLargeButton(this, {QStringLiteral("voiceButton"), tr("Voice\nControl"), QStringLiteral("voice"),
                                         [this]() { OnShowVoice(); }, tr("Build the part by speaking")}),
#endif
              }},
             {tr("Import"),
              {MakeLargeButton(this, {QStringLiteral("importButton"), tr("Import"), QStringLiteral("import-model"),
                                      [this]() { OnImport(); }, tr("Opens a file from another program in a new tab")}),
               MakeLargeButton(this, {QStringLiteral("pointCloudButton"), tr("Point\nCloud"), QStringLiteral("point-cloud"),
                                      [this]() { commands_->clouds.OnAttachPointCloud(); }, tr("Shows the points of a 3D scanner beside the model")})}},
             {tr("Mesh"),
              {MakeLargeButton(this, {QStringLiteral("meshToSolidButton"), tr("Convert\nto Solid"), QStringLiteral("mesh-to-solid"),
                                      [this]() { OnMeshToSolid(); }, tr("Makes a solid from an imported mesh")}),
               MakeSmallButtons(this, {CommandItem("meshCombineButton", tr("Combine"), "mesh.combine",
                                                   tr("Joins meshes, cuts one out of another, or keeps the overlap")),
                                       CommandItem("meshCutButton", tr("Cut"), "mesh.cut", tr("Cuts off one side of a mesh at a plane")),
                                       CommandItem("meshShellButton", tr("Shell"), "mesh.shell", tr("Hollows a mesh"))}),
               MakeSmallButtons(this, {CommandItem("meshSmoothButton", tr("Smooth"), "mesh.smooth", tr("Evens out bumps of a mesh")),
                                       CommandItem("meshRemeshButton", tr("Remesh"), "mesh.remesh",
                                                   tr("Gives a mesh even triangles of a size you set")),
                                       CommandItem("meshReduceButton", tr("Reduce"), "mesh.reduce",
                                                   tr("Follows the same surface with fewer triangles"))}),
               MakeSmallButtons(this, {CommandItem("meshRepairButton", tr("Repair"), "mesh.repair",
                                                   tr("Closes openings and turns triangles the right way")),
                                       CommandItem("meshFillButton", tr("Erase and Fill"), "mesh.fill",
                                                   tr("Takes out a bump or a flaw and closes the place smoothly")),
                                       CommandItem("meshBridgeButton", tr("Bridge"), "mesh.bridge", tr("Joins two openings with a band"))}),
               MakeSmallButtons(this, {CommandItem("meshTextureButton", tr("Texture"), "mesh.texture",
                                                   tr("Raises bumps, a knurl or a picture on a mesh")),
                                       CommandItem("solidToMeshButton", tr("Convert to Mesh"), "mesh.from_solid",
                                                   tr("Turns a solid into triangles"))})}},
             {tr("Scan"),
              {MakeLargeButton(this, {QStringLiteral("findRegionsButton"), tr("Find\nRegions"), QStringLiteral("scan-regions"),
                                      [this]() { OnFindRegions(); }, tr("Finds the flat, round and freeform parts of a 3D scan")}),
               MakeLargeButton(this, {QStringLiteral("placeScanButton"), tr("Place\nScan"), QStringLiteral("scan-place"),
                                      [this]() { OnPlaceScan(); }, tr("Lines a 3D scan up with the axes")}),
               MakeLargeButton(this, {QStringLiteral("fitSurfacesButton"), tr("Fit\nSurfaces"), QStringLiteral("scan-surfaces"),
                                      [this]() { OnFitSurfaces(); }, tr("Puts exact flat and round surfaces on the regions of a 3D scan")}),
               MakeLargeButton(this, {QStringLiteral("fitFreeformButton"), tr("Fit\nFreeform"), QStringLiteral("scan-freeform"),
                                      [this]() { OnFitFreeform(); }, tr("Lays smooth surfaces over the sculpted regions of a 3D scan")}),
               MakeLargeButton(this, {QStringLiteral("scanSolidButton"), tr("Make\nSolid"), QStringLiteral("scan-solid"),
                                      [this]() { OnScanSolid(); }, tr("Joins the surfaces of a 3D scan to one solid")}),
               MakeLargeButton(this, {QStringLiteral("scanDeviationButton"), tr("Scan\nDeviation"), QStringLiteral("scan-deviation"),
                                      [this]() { OnScanDeviation(); }, tr("Shows in color how far a model is from a scan")})}},
             {tr("Export"),
              {MakeLargeButton(this, {QStringLiteral("exportButton"), tr("Export"), QStringLiteral("export"),
                                      [this]() { OnExportModel(); }, tr("STEP, IGES, BREP, STL, 3MF, OBJ, PLY or glTF")}),
               MakeLargeButton(this, {QStringLiteral("exportStlButton"), tr("Export\nSTL"), QStringLiteral("export-stl"),
                                      [this]() { OnExportStl(); }, tr("For 3D printing")}),
               MakeLargeButton(this, {QStringLiteral("exportStepButton"), tr("Export\nSTEP"), QStringLiteral("export-step"),
                                      [this]() { OnExportStep(); }, tr("For other CAD software")})}}}),
        tr("Manage"));
}

void DesktopWorkspace::BuildViewTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto projection = [this](Projection kind) { return [this, kind]() { viewCube_->SetProjection(kind); }; };
    auto* projections = MakeSmallButtons(
        this, {{QStringLiteral("orthographicButton"), tr("Orthographic"), QStringLiteral("orthographic"),
                projection(Projection::Orthographic), tr("Parallel edges stay parallel")},
               {QStringLiteral("perspectiveButton"), tr("Perspective"), QStringLiteral("perspective"),
                projection(Projection::Perspective), tr("Far parts look smaller")},
               {QStringLiteral("perspectiveOrthoFacesButton"), tr("Perspective with Ortho Faces"),
                QStringLiteral("perspective-ortho-faces"), projection(Projection::PerspectiveOrthoFaces),
                tr("Perspective, but flat when you look squarely at a side of the view cube")}});
    for (auto* button : projections->findChildren<QToolButton*>()) {
        button->setCheckable(true);
    }
    auto* cube = MakeLargeButton(this, {QStringLiteral("viewCubeButton"), tr("View\nCube"), QStringLiteral("iso-view"),
                                        [this]() {
                                            auto options = viewCube_->Options();
                                            options.showCube = !options.showCube;
                                            viewCube_->ChangeViewOptions(options);
                                        },
                                        tr("Shows or hides the cube that turns the view")});
    cube->setCheckable(true);
    const auto theme = [this](ThemeName name) {
        return [this, name]() {
            RememberTheme(name);
            ApplyTheme(name);
        };
    };
    auto* reverse = MakeSmallButtons(
        this, {{QStringLiteral("reverseZoomButton"), tr("Reverse Zoom"), QStringLiteral("reverse-zoom"),
                [this]() {
                    const bool on = findChild<QToolButton*>(QStringLiteral("reverseZoomButton"))->isChecked();
                    Settings().setValue(QStringLiteral("reverseZoom"), on);
                    if (viewport_) {
                        viewport_->SetReverseZoom(on);
                    }
                },
                tr("Rolling the wheel away from you zooms out instead of in")}});
    auto* reverseButton = reverse->findChild<QToolButton*>(QStringLiteral("reverseZoomButton"));
    reverseButton->setCheckable(true);
    reverseButton->setChecked(Settings().value(QStringLiteral("reverseZoom"), false).toBool());

    auto* section = MakeLargeButton(this, CommandItem("sectionButton", tr("Section\nView"), "tools.section",
                                                      tr("Cuts the picture of the model open at a plane. The arrow has quarter sections")));
    section->setPopupMode(QToolButton::MenuButtonPopup);
    auto* sectionMenu = new QMenu(section);
    for (const char* id : {"tools.section", "tools.quarter_section", "tools.three_quarter_section", "tools.end_section"}) {
        const QString command = QString::fromLatin1(id);
        auto* action = sectionMenu->addAction(CommandLabel(command), this, [this, command]() { ExecuteRegistryCommand(command); });
        action->setObjectName(command);
        SetThemedIcon(action, QString::fromStdString(shell::CommandRegistry::Instance().FindById(id)->iconName));
    }
    section->setMenu(sectionMenu);

    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Visibility"),
              {MakeVisibilityButton(),
               large(CommandItem("isolateButton", tr("Isolate"), "view.isolate", tr("Hides every body except the selected ones"))),
               MakeSmallButtons(this, {CommandItem("hideBodyButton", tr("Hide"), "view.hide", tr("Hides the selected bodies")),
                                       CommandItem("showAllButton", tr("Show All"), "view.show_all", tr("Shows every hidden body")),
                                       CommandItem("partColorsButton", tr("Part Colors"), "view.part_colors",
                                                   tr("Gives every part a color of its own. Again shows the materials"))}),
               large(CommandItem("freedomButton", tr("Degrees of\nFreedom"), "view.freedom",
                                 tr("Shows with arrows how each placed part can still move")))}},
             {tr("Appearance"),
              {MakeStyleButton(),
               MakeShadowButtons(),
               projections,
               section,
               large({QStringLiteral("appearanceButton"), tr("Appearance"), QStringLiteral("appearance"),
                      [this]() { OnShowAppearanceStudio(); }, tr("Finish of the bodies")})}},
             {tr("Navigate"),
              {large(CommandItem("fitButton", tr("Zoom\nAll"), "view.fit_all")),
               large(CommandItem("homeButton", tr("Home\nView"), "view.iso")),
               MakeSmallButtons(this, {CommandItem("lookAtButton", tr("Look At"), "view.look_at",
                                                   tr("Turns the selected flat face to the front")),
                                       CommandItem("previousViewButton", tr("Previous"), "view.previous"),
                                       CommandItem("zoomWindowButton", tr("Zoom Window"), "view.zoom_window")}),
               cube}},
             {tr("Windows"),
              {MakeSmallButtons(this, {{QStringLiteral("sideBySideButton"), tr("Side by Side"), QStringLiteral("windows-side-by-side"),
                                        [this]() { tiles_->ArrangeWindows(WindowLayout::SideBySide); }, tr("Shows all open documents beside each other. Again shows one")},
                                       {QStringLiteral("stackWindowsButton"), tr("Stacked"), QStringLiteral("windows-stacked"),
                                        [this]() { tiles_->ArrangeWindows(WindowLayout::Stacked); }, tr("Shows all open documents below each other. Again shows one")}})}},
             {tr("Theme"),
              {MakeSmallButtons(this, {{QStringLiteral("lightThemeButton"), tr("Light"), QStringLiteral("light-theme"), theme(ThemeName::Light), {}},
                                       {QStringLiteral("darkThemeButton"), tr("Dark"), QStringLiteral("dark-theme"), theme(ThemeName::Dark), {}},
                                       {QStringLiteral("blueprintThemeButton"), tr("Blueprint"), QStringLiteral("blueprint-theme"), theme(ThemeName::Blueprint), {}}})}},
             {tr("Options"),
              {large({QStringLiteral("workspaceButton"), tr("Workspace"), QStringLiteral("workspace-preset"), {}, tr("Chooses which tabs and commands the ribbon shows")}),
               reverse}}}),
        tr("View"));
    for (const char* name : {"partColorsButton", "sideBySideButton", "stackWindowsButton"}) {
        findChild<QToolButton*>(QString::fromLatin1(name))->setCheckable(true);
    }
    viewCube_->UpdateViewButtons();
    ShowViewLook();
}

void DesktopWorkspace::OnShowAppearanceStudio() {
    if (!viewport_) return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("PBR Visualization Studio (%1)").arg(activeMaterialName_));
    auto* form = new QFormLayout(&dlg);
    auto* combo = new QComboBox(&dlg);
    for (const auto& option : AppearancesFor(activeMaterial_)) {
        combo->addItem(option.label, option.id);
    }
    combo->setCurrentIndex(qMax(0, combo->findData(activeAppearanceId_)));
    form->addRow(tr("Material:"), new QLabel(activeMaterialName_, &dlg));
    form->addRow(tr("Compatible Appearance:"), combo);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(btns);
    if (dlg.exec() != QDialog::Accepted) return;
    const QString presetId = combo->currentData().toString();
    if (appearanceCombo_) {
        const int found = appearanceCombo_->findData(presetId);
        if (found >= 0) {
            appearanceCombo_->setCurrentIndex(found);
            return;
        }
    }
    activeAppearanceId_ = presetId;
    viewport_->ApplyAppearancePreset(presetId.toStdString());
    emit StatusMessage(tr("Applied PBR appearance: %1 (%2)").arg(combo->currentText(), activeMaterialName_));
}

void DesktopWorkspace::OnAppearanceChanged(int index) {
    if (!appearanceCombo_ || index < 0 || index >= appearanceCombo_->count()) {
        return;
    }
    const QString presetId = appearanceCombo_->itemData(index).toString();
    if (presetId.isEmpty()) {
        return;
    }
    activeAppearanceId_ = presetId;
    if (viewport_) {
        viewport_->ApplyAppearancePreset(presetId.toStdString());
    }
    KeepMaterialInConfiguration();
    UpdateDocumentTitle();
    RefreshRender();
    emit StatusMessage(tr("Appearance: %1 (Material: %2)")
                           .arg(appearanceCombo_->currentText(), activeMaterialName_));
}

} // namespace spark3d::ui::desktop
