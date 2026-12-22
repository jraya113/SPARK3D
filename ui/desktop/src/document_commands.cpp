#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "material_catalog.hpp"
#include "spark3d/document/document_session.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <map>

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
    fileMenu->addAction(tr("New Part (.ipt)"), this, &DesktopWorkspace::OnNewPart);
    fileMenu->addAction(tr("New Assembly (.iam)"), this, &DesktopWorkspace::OnNewAssembly);
    fileMenu->addAction(tr("New Drawing (.idw)"), this, &DesktopWorkspace::OnNewDrawing);
    fileMenu->addAction(tr("New Presentation (.ipn)"), this, &DesktopWorkspace::OnNewPresentation);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Open..."), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.open")); });
    fileMenu->addAction(tr("Save"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("file.save")); });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("Export STL (3D Print)..."), this, &DesktopWorkspace::OnExportStl);
    fileMenu->addAction(tr("Export STEP..."), this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(this, tr("Export STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
        if (out.isEmpty()) return;
        io::AssemblyDocument doc;
        doc.name = "SPARK3D_Part";
        for (const auto& b : bodies) {
            auto s = session_.GetBodyShape(b.id);
            if (s) doc.roots.push_back({b.id, s.value, {}, false, {}, {}});
        }
        const auto res = io::IoPipeline::ExportStep(doc, ToPath(out));
        emit StatusMessage(res.ok ? tr("Exported STEP: %1").arg(out) : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    fileMenu->addSeparator();
    fileMenu->addAction(tr("iProperties..."), this, &DesktopWorkspace::OnShowParameterTable);
    fileBtn->setMenu(fileMenu);
    qat->addWidget(fileBtn);
    qat->addSeparator();

    auto* newBtn = new QToolButton(qat);
    newBtn->setText(tr("New"));
    newBtn->setToolTip(tr("New Part (.ipt), Assembly (.iam), Drawing (.idw), or Presentation (.ipn)"));
    newBtn->setPopupMode(QToolButton::InstantPopup);
    auto* newMenu = new QMenu(newBtn);
    newMenu->addAction(tr("New Part (.ipt)"), this, &DesktopWorkspace::OnNewPart);
    newMenu->addAction(tr("New Assembly (.iam)"), this, &DesktopWorkspace::OnNewAssembly);
    newMenu->addAction(tr("New Drawing (.idw)"), this, &DesktopWorkspace::OnNewDrawing);
    newMenu->addAction(tr("New Presentation (.ipn)"), this, &DesktopWorkspace::OnNewPresentation);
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
    if (id == "file.new") { OnNewPart(); }
    else if (id == "file.save") {
        const QString out = QFileDialog::getSaveFileName(this, tr("Save STEP"), QStringLiteral("part.step"), tr("STEP Files (*.step *.stp)"));
        if (!out.isEmpty()) {
#ifdef SPARK3D_HAS_PRESENTATION
            io::AssemblyDocument doc;
            for (const auto& b : session_.ListBodies()) {
                auto s = session_.GetBodyShape(b.id);
                if (s) doc.roots.push_back({b.id, s.value, {}, false, {}, {}});
            }
            const auto res = io::IoPipeline::ExportStep(doc, ToPath(out));
            emit StatusMessage(res.ok ? tr("Saved STEP: %1").arg(out) : QString::fromStdString(res.error));
#endif
        }
    }
    else if (id == "edit.undo") { OnUndo(); }
    else if (id == "edit.redo") { OnRedo(); }
    else if (id == "ui.toggle_mode") { emit ModeSwitchRequested(); }
    else if (id == "view.fit_all" && viewport_) { viewport_->FitAll(); }
    else if (id == "view.iso" && viewport_) { viewport_->SetStandardView(viewport::StandardView::Isometric); }
    else if (id == "model.extrude" || id == "model.offset_face") { OnPushPullSelected(); }
    else if (id == "model.shell") { OnShellSelected(); }
    else if (id == "model.hole") { OnHoleWizard(); }
    else if (id == "model.fillet") { OnFilletSelected(); }
    else if (id == "model.chamfer") { OnChamferSelected(); }
    else if (id == "model.delete_heal") { OnDeleteFaceHeal(); }
    else if (id == "sketch.on_face") {
        OnStartFaceSketch();
        EnterContextualSketchTab();
    } else if (id == "sketch.project") { OnProjectGeometry(); }
    else if (id == "sketch.finish") { ExitContextualSketchTab(); }
    else {
        emit StatusMessage(tr("Command executed: %1").arg(commandId));
    }
}

void DesktopWorkspace::OnNewPart() {
    if (inContextualSketch_) {
        ExitContextualSketchTab();
    }
    const QString docName = tr("Part%1.ipt").arg(++docCounter_);
    if (modelBrowser_) {
        modelBrowser_->setHeaderLabel(docName);
    }
    if (activeDocTab_) {
        activeDocTab_->setText(docName);
    }
    SelectRibbonTabByName(tr("3D Model"));
    if (errorLabel_) {
        errorLabel_->clear();
    }
    emit StatusMessage(tr("Started new Part (%1) — switched to 3D Model ribbon.").arg(docName));
}

void DesktopWorkspace::OnNewAssembly() {
    if (inContextualSketch_) {
        ExitContextualSketchTab();
    }
    const QString docName = tr("Assembly%1.iam").arg(++docCounter_);
    if (modelBrowser_) {
        modelBrowser_->setHeaderLabel(docName);
    }
    if (activeDocTab_) {
        activeDocTab_->setText(docName);
    }
    SelectRibbonTabByName(tr("Assemble"));
    if (errorLabel_) {
        errorLabel_->clear();
    }
    emit StatusMessage(tr("Started new Assembly (%1) — switched to Assemble ribbon.").arg(docName));
}

void DesktopWorkspace::OnNewDrawing() {
    if (inContextualSketch_) {
        ExitContextualSketchTab();
    }
    const QString docName = tr("Drawing%1.idw").arg(++docCounter_);
    if (modelBrowser_) {
        modelBrowser_->setHeaderLabel(docName);
    }
    if (activeDocTab_) {
        activeDocTab_->setText(docName);
    }
    SelectRibbonTabByName(tr("Drawing"));
#ifdef SPARK3D_HAS_PRESENTATION
    const auto bodies = session_.ListBodies();
    if (!bodies.empty()) {
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (shape) {
            const auto proj = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
            if (proj.ok) {
                emit StatusMessage(tr("Started new Drawing (%1) — Front view projected (%2 visible, %3 hidden edges).")
                                       .arg(docName)
                                       .arg(proj.value.visibleSharp.size())
                                       .arg(proj.value.hiddenSharp.size()));
                return;
            }
        }
    }
#endif
    emit StatusMessage(tr("Started new Drawing (%1) — switched to Drawing ribbon.").arg(docName));
}

void DesktopWorkspace::OnNewPresentation() {
    if (inContextualSketch_) {
        ExitContextualSketchTab();
    }
    const QString docName = tr("Presentation%1.ipn").arg(++docCounter_);
    if (modelBrowser_) {
        modelBrowser_->setHeaderLabel(docName);
    }
    if (activeDocTab_) {
        activeDocTab_->setText(docName);
    }
    SelectRibbonTabByName(tr("Presentation"));
#ifdef SPARK3D_HAS_PRESENTATION
    const auto bodies = session_.ListBodies();
    if (!bodies.empty()) {
        std::map<std::string, kernel::Shape> partShapes;
        for (const auto& b : bodies) {
            auto s = session_.GetBodyShape(b.id);
            if (s) {
                partShapes[b.id] = s.value;
            }
        }
        const auto order = presentation::PresentationEngine::AutoSequenceParts(
            partShapes, {0.0, 0.0, 1.0}, 100.0, 6);
        emit StatusMessage(tr("Started new Presentation (%1) — %2 part(s) sequenced.")
                               .arg(docName)
                               .arg(order.size()));
        return;
    }
#endif
    emit StatusMessage(tr("Started new Presentation (%1) — switched to Presentation ribbon.").arg(docName));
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

void DesktopWorkspace::OnExportStl() {
#ifdef SPARK3D_HAS_PRESENTATION
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        emit StatusMessage(tr("No solid body to export."));
        return;
    }
    const QString out = QFileDialog::getSaveFileName(this, tr("Export STL"), QStringLiteral("part.stl"), tr("STL Files (*.stl)"));
    if (out.isEmpty()) return;
    const auto shape = session_.GetBodyShape(bodies.front().id);
    if (!shape) return;
    const auto res = io::IoPipeline::ExportStl(shape.value, ToPath(out), true);
    emit StatusMessage(res.ok ? tr("Exported STL: %1").arg(out) : QString::fromStdString(res.error));
#else
    emit StatusMessage(tr("IO module unavailable."));
#endif
}

} // namespace spark3d::ui::desktop
