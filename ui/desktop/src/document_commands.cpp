#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "material_catalog.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildQuickAccessToolbar() {
    auto* qat = new QToolBar(tr("Quick Access Toolbar"), this);
    qat->setObjectName(QStringLiteral("InventorQAT"));
    qat->setMovable(false);
    qat->setFloatable(false);
    qat->setIconSize(QSize(16, 16));

    auto addQatBtn = [&](const QString& label, const QString& cmdId) {
        auto* act = qat->addAction(label);
        connect(act, &QAction::triggered, this, [this, cmdId]() {
            ExecuteRegistryCommand(cmdId);
        });
    };

    auto* fileBtn = new QToolButton(qat);
    fileBtn->setText(tr("File"));
    fileBtn->setPopupMode(QToolButton::InstantPopup);
    fileBtn->setStyleSheet(QStringLiteral(
        "QToolButton { background: #ea580c; color: #ffffff; font-weight: 700; padding: 3px 14px; border-radius: 3px; }"
        "QToolButton:hover { background: #c2410c; }"));
    auto* fileMenu = new QMenu(fileBtn);
    fileMenu->addAction(tr("New Part"), this, &DesktopWorkspace::OnNewPart);
    fileMenu->addAction(tr("New Assembly"), this, &DesktopWorkspace::OnNewAssembly);
    fileMenu->addAction(tr("New Drawing"), this, &DesktopWorkspace::OnNewDrawing);
    fileMenu->addAction(tr("New Presentation"), this, &DesktopWorkspace::OnNewPresentation);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Open..."), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.open")); });
    fileMenu->addAction(tr("Save"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.save")); });
    fileMenu->addAction(tr("Save As..."), this, &DesktopWorkspace::OnSaveAs);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Export STL (3D Print)..."), this, &DesktopWorkspace::OnExportStl);
    fileMenu->addAction(tr("Export STEP..."), this, &DesktopWorkspace::OnExportStep)
        ->setObjectName(QStringLiteral("exportStepAction"));
    fileMenu->addSeparator();
    fileMenu->addAction(tr("iProperties..."), this, &DesktopWorkspace::OnShowParameterTable);
    fileBtn->setMenu(fileMenu);
    qat->addWidget(fileBtn);
    qat->addSeparator();

    auto* newBtn = new QToolButton(qat);
    newBtn->setText(tr("New"));
    newBtn->setToolTip(tr("New Part or Assembly, or a Drawing or Presentation of the current model"));
    newBtn->setPopupMode(QToolButton::InstantPopup);
    auto* newMenu = new QMenu(newBtn);
    newMenu->addAction(tr("New Part"), this, &DesktopWorkspace::OnNewPart);
    newMenu->addAction(tr("New Assembly"), this, &DesktopWorkspace::OnNewAssembly);
    newMenu->addAction(tr("New Drawing"), this, &DesktopWorkspace::OnNewDrawing);
    newMenu->addAction(tr("New Presentation"), this, &DesktopWorkspace::OnNewPresentation);
    newBtn->setMenu(newMenu);
    qat->addWidget(newBtn);
    addQatBtn(tr("Open"), QStringLiteral("file.open"));
    addQatBtn(tr("Save"), QStringLiteral("file.save"));
    qat->addSeparator();
    addQatBtn(tr("Undo"), QStringLiteral("edit.undo"));
    addQatBtn(tr("Redo"), QStringLiteral("edit.redo"));
    qat->addSeparator();

    // Inventor 2021 QAT Material & Appearance dropdowns (coupled so Appearance only offers
    // physically compatible finishes for the selected Material).
    materialCombo_ = new QComboBox(qat);
    materialCombo_->setObjectName(QStringLiteral("materialChoice"));
    for (const auto& m : MaterialCatalog()) {
        materialCombo_->addItem(QString::fromLatin1(m.name));
    }
    materialCombo_->setToolTip(tr("Physical Material (updates density and compatible Appearances)"));
    materialCombo_->setFixedWidth(122);
    connect(materialCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnMaterialChanged);
    qat->addWidget(materialCombo_);

    appearanceCombo_ = new QComboBox(qat);
    appearanceCombo_->setToolTip(tr("Appearance (filtered to finishes compatible with selected Material)"));
    appearanceCombo_->setFixedWidth(148);
    connect(appearanceCombo_, &QComboBox::currentIndexChanged,
            this, &DesktopWorkspace::OnAppearanceChanged);
    qat->addWidget(appearanceCombo_);

    // Populate initial compatible appearances for Generic material.
    OnMaterialChanged(0);

    addToolBar(Qt::TopToolBarArea, qat);
    addToolBarBreak(Qt::TopToolBarArea);
}

void DesktopWorkspace::ExecuteRegistryCommand(const QString& commandId) {
    const std::string id = commandId.toStdString();
    if (inSketch_) {
        if (id == "edit.undo" || id == "edit.redo") { SketchUndo(id == "edit.redo"); return; }
        if (id == "view.fit_all") { FitSketch(); return; }
        if (id == "sketch.finish") { OnFinishSketch(); return; }
        if (id == "sketch.cancel") { OnCancelSketch(); return; }
        if (RunSketchCommand(id)) { return; }
        if (id.starts_with("model.") || id.starts_with("asm.") || id.starts_with("view.") || id == "sketch.on_face") {
            Refuse(tr("Finish the sketch first."));
            return;
        }
    }
    if (id == "file.new") { OnNewPart(); }
    else if (id == "file.open") { OnOpen(); }
    else if (id == "file.save") { OnSave(); }
    else if (id == "file.save_as") { OnSaveAs(); }
    else if (id == "file.export_step") { OnExportStep(); }
    else if (id == "file.export_stl") { OnExportStl(); }
    else if (id == "edit.undo") { OnUndo(); }
    else if (id == "edit.redo") { OnRedo(); }
    else if (id == "ui.toggle_mode") { emit ModeSwitchRequested(); }
    else if (id == "view.fit_all" && viewport_) { viewport_->FitAll(); }
    else if (id == "view.iso" && viewport_) { viewport_->SetStandardView(viewport::StandardView::Isometric); }
    else if (id == "model.extrude") { OnExtrude(); }
    else if (id == "model.offset_face") { OnPushPullSelected(); }
    else if (id == "model.revolve") { OnRevolve(); }
    else if (id == "model.shell") { OnShellSelected(); }
    else if (id == "model.hole") { OnHoleWizard(); }
    else if (id == "model.fillet") { OnFilletSelected(); }
    else if (id == "model.chamfer") { OnChamferSelected(); }
    else if (id == "model.delete_heal") { OnDeleteFaceHeal(); }
    else if (id == "asm.place") { OnPlaceComponent(); }
    else if (id == "asm.joint") { OnJoint(); }
    else if (id == "asm.align") { OnConstrain(); }
    else if (id == "sketch.on_face") { OnStartFaceSketch(); }
    else if (id.starts_with("sketch.")) { Refuse(tr("Start a sketch first.")); }
    else {
        Refuse(tr("This command is not available yet."));
    }
}

void DesktopWorkspace::BuildShortcuts() {
    for (const auto& command : shell::CommandRegistry::Instance().AllCommands()) {
        if (command.shortcut.empty() || command.id == "ui.toggle_mode") {
            continue; // The shell owns the mode switch, because it must work in tablet mode too.
        }
        const QString id = QString::fromStdString(command.id);
        auto* action = new QAction(QString::fromStdString(command.label), this);
        action->setObjectName(id);
        action->setShortcut(QKeySequence(QString::fromStdString(command.shortcut)));
        // The tablet workspace is in the same window, so stay silent while it is shown.
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        if (command.id == "sketch.finish") {
            connect(action, &QAction::triggered, this, &DesktopWorkspace::OnSketchEscape);
        } else {
            connect(action, &QAction::triggered, this, [this, id]() { ExecuteRegistryCommand(id); });
        }
        addAction(action);
        if (command.sketchOnly) {
            action->setEnabled(false);
            sketchShortcuts_.push_back(action);
        } else if (command.id.starts_with("model.") || command.id.starts_with("asm.") ||
                   command.id == "view.iso" || command.id == "sketch.on_face") {
            modelShortcuts_.push_back(action); // Delete, for one, belongs to the sketch while one is open.
        }
    }
}

void DesktopWorkspace::OnNewPart() {
    if (StartNewDocument(tr("Part%1"))) {
        SelectRibbonTabByName(tr("3D Model"));
    }
}

void DesktopWorkspace::OnNewAssembly() {
    if (StartNewDocument(tr("Assembly%1"))) {
        SelectRibbonTabByName(tr("Assemble"));
    }
}

void DesktopWorkspace::OnNewDrawing() {
    if (!OnFinishSketch()) {
        return;
    }
    SelectRibbonTabByName(tr("Drawing"));
    emit StatusMessage(tr("Drawings show the current model."));
}

void DesktopWorkspace::OnNewPresentation() {
    if (!OnFinishSketch()) {
        return;
    }
    SelectRibbonTabByName(tr("Presentation"));
    emit StatusMessage(tr("Presentations show the current model."));
}

void DesktopWorkspace::OnUndo() {
    Report(session_.Undo(), tr("Undid last operation."));
}

void DesktopWorkspace::OnRedo() {
    Report(session_.Redo(), tr("Redid operation."));
}

void DesktopWorkspace::OnShowParameterTable() {
    auto* docSession = dynamic_cast<document::DocumentSession*>(&session_);
    if (!docSession) {
        emit StatusMessage(tr("fx Parameter Table unavailable for this session type."));
        return;
    }
    QDialog dlg(this, Qt::Tool | Qt::WindowStaysOnTopHint);
    dlg.setWindowTitle(tr("Parameters (Always on Top)"));
    dlg.resize(520, 340);
    auto* layout = new QVBoxLayout(&dlg);
    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({tr("Name"), tr("Expression"), tr("Value")});
    table->horizontalHeader()->setStretchLastSection(true);
    const auto params = docSession->ListGlobalParameters();
    table->setRowCount(static_cast<int>(params.size()) + 1);
    for (int i = 0; i < static_cast<int>(params.size()); ++i) {
        table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(params[i].name)));
        table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(params[i].expression)));
        table->setItem(i, 2, new QTableWidgetItem(QString::number(params[i].value)));
    }
    layout->addWidget(table);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(btns);
    if (dlg.exec() == QDialog::Accepted) {
        bool mutated = false;
        QStringList errors;
        for (int r = 0; r < table->rowCount(); ++r) {
            const auto* nItem = table->item(r, 0);
            const auto* eItem = table->item(r, 1);
            if (nItem && eItem && !nItem->text().trimmed().isEmpty() && !eItem->text().trimmed().isEmpty()) {
                const auto res = docSession->SetGlobalParameter(
                    nItem->text().trimmed().toStdString(),
                    eItem->text().trimmed().toStdString());
                if (res.ok) {
                    mutated = true;
                } else {
                    errors << nItem->text().trimmed() + QStringLiteral(": ") + QString::fromStdString(res.error);
                }
            }
        }
        if (!errors.isEmpty()) {
            Refuse(tr("Some parameters were not changed. %1").arg(errors.join(QStringLiteral("; "))));
        } else if (mutated) {
            errorLabel_->clear();
            emit StatusMessage(tr("fx Parameter Table evaluated and propagated."));
        }
        if (mutated) {
            emit DocumentMutated();
        }
    }
}

bool DesktopWorkspace::RequireBodies() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("Add a body first."));
        return false;
    }
    return true;
}

void DesktopWorkspace::ReportFile(const kernel::Result<bool>& result, const QString& success) {
    if (!result.ok) {
        Refuse(QString::fromStdString(result.error));
        return;
    }
    errorLabel_->clear();
    emit StatusMessage(success);
}

void DesktopWorkspace::OnExportStl() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export STL"), QStringLiteral("part.stl"), tr("STL Files (*.stl)"));
    if (file.isEmpty()) {
        return;
    }
    const auto shape = AllBodies(session_);
    if (!shape) {
        Refuse(QString::fromStdString(shape.error));
        return;
    }
    ReportFile(io::IoPipeline::ExportStl(shape.value, ToPath(file), true),
               tr("Exported %1 bodies to %2.").arg(session_.ListBodies().size()).arg(file));
#else
    Refuse(tr("This build cannot export files."));
#endif
}

void DesktopWorkspace::OnExportStep() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
    if (file.isEmpty()) {
        return;
    }
    ReportFile(io::IoPipeline::ExportStep(AssemblyOf(session_, "SPARK3D_Part"), ToPath(file)),
               tr("Exported STEP: %1").arg(file));
#else
    Refuse(tr("This build cannot export files."));
#endif
}

} // namespace spark3d::ui::desktop
