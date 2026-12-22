#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "material_catalog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildVisualizeTab() {
    // Visualize & Automate tab — Inventor grouped panels (Appearance | iLogic | Devices)
    auto* btnVizStudio = MakeLargeButton(this, tr("PBR\nStudio"), QStringLiteral("viz"));
    auto* btnRules = MakeLargeButton(this, tr("iLogic\nRules"), QStringLiteral("fx"));
    auto* btnShortcuts = MakeLargeButton(this, tr("Shortcuts"), QStringLiteral("sketch"));
    auto* btnSpaceMouse = MakeLargeButton(this, tr("Space\nMouse"), QStringLiteral("revolve"));
    connect(btnVizStudio, &QToolButton::clicked, this, [this]() {
        if (!viewport_) return;
        QDialog dlg(this);
        dlg.setWindowTitle(tr("PBR Visualization Studio (%1)").arg(activeMaterialName_));
        auto* form = new QFormLayout(&dlg);
        auto* combo = new QComboBox(&dlg);
        const auto& catalog = MaterialCatalog();
        const int matIdx = materialCombo_ ? materialCombo_->currentIndex() : 0;
        const auto& mat = catalog[(matIdx >= 0 && matIdx < static_cast<int>(catalog.size()))
                                      ? static_cast<std::size_t>(matIdx)
                                      : 0u];
        for (const auto& opt : mat.allowedAppearances) {
            combo->addItem(QString::fromLatin1(opt.label), QString::fromLatin1(opt.id));
        }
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
    });
    connect(btnRules, &QToolButton::clicked, this, &DesktopWorkspace::OnShowParameterTable);
    connect(btnShortcuts, &QToolButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Keyboard Shortcuts — Command Registry"));
        dlg.resize(520, 380);
        auto* v = new QVBoxLayout(&dlg);
        auto* tbl = new QTableWidget(&dlg);
        const auto& cmds = shell::CommandRegistry::Instance().AllCommands();
        tbl->setColumnCount(3);
        tbl->setHorizontalHeaderLabels({tr("Command ID"), tr("Label"), tr("Shortcut")});
        tbl->horizontalHeader()->setStretchLastSection(true);
        tbl->setRowCount(static_cast<int>(cmds.size()));
        for (int i = 0; i < static_cast<int>(cmds.size()); ++i) {
            const auto& c = cmds[static_cast<std::size_t>(i)];
            tbl->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(c.id)));
            tbl->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(c.label)));
            tbl->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(c.shortcut)));
        }
        v->addWidget(tbl);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        v->addWidget(btns);
        dlg.exec();
    });
    connect(btnSpaceMouse, &QToolButton::clicked, this, &DesktopWorkspace::OnShowSpaceMouseSettings);
    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
            {tr("Appearance"), {btnVizStudio}},
            {tr("iLogic"), {btnRules, btnShortcuts}},
            {tr("Devices"), {btnSpaceMouse}},
        }),
        tr("Visualize"));
}

void DesktopWorkspace::OnMaterialChanged(int index) {
    const auto& catalog = MaterialCatalog();
    if (index < 0 || index >= static_cast<int>(catalog.size())) {
        return;
    }
    const auto& mat = catalog[static_cast<std::size_t>(index)];
    activeMaterialName_ = QString::fromLatin1(mat.name);
    activeMaterialDensityKgM3_ = mat.densityKgM3;
    activeAppearanceId_ = QString::fromLatin1(mat.defaultAppearanceId);

    if (appearanceCombo_) {
        appearanceCombo_->blockSignals(true);
        appearanceCombo_->clear();
        int defaultIdx = 0;
        for (std::size_t i = 0; i < mat.allowedAppearances.size(); ++i) {
            const auto& opt = mat.allowedAppearances[i];
            appearanceCombo_->addItem(QString::fromLatin1(opt.label), QString::fromLatin1(opt.id));
            if (activeAppearanceId_ == QLatin1String(opt.id)) {
                defaultIdx = static_cast<int>(i);
            }
        }
        appearanceCombo_->setCurrentIndex(defaultIdx);
        appearanceCombo_->blockSignals(false);
    }

    if (viewport_) {
        viewport_->ApplyAppearancePreset(activeAppearanceId_.toStdString());
    }
    if (activeDocTab_) {
        UpdateDocumentTitle(); // Not while the window is being built
    }
    emit StatusMessage(tr("Material: %1 (%2 kg/m³) — Appearance: %3")
                           .arg(activeMaterialName_)
                           .arg(activeMaterialDensityKgM3_, 0, 'f', 0)
                           .arg(appearanceCombo_ ? appearanceCombo_->currentText() : activeAppearanceId_));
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
    UpdateDocumentTitle();
    emit StatusMessage(tr("Appearance: %1 (Material: %2)")
                           .arg(appearanceCombo_->currentText(), activeMaterialName_));
}

} // namespace spark3d::ui::desktop
