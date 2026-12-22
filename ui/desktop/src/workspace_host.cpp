#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"

#include <QComboBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

namespace {

QString NameOf(const QToolButton& button, const QString& tab) {
    return button.objectName().isEmpty() ? QStringLiteral("%1/%2").arg(tab, button.text().simplified())
                                         : button.objectName();
}

} // namespace

std::vector<shell::HostCommand> DesktopWorkspace::Commands() const {
    std::vector<shell::HostCommand> out;
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (i == sketchTabIndex_) {
            continue; // These only work while a sketch is open.
        }
        const QString tab = ribbon_->tabText(i);
        for (const auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            const QString label = button->text().simplified();
            if (!label.isEmpty()) {
                out.push_back({NameOf(*button, tab).toStdString(), label.toStdString(), tab.toStdString()});
            }
        }
    }
    return out;
}

bool DesktopWorkspace::RunCommand(const std::string& name) {
    const QString wanted = QString::fromStdString(name);
    for (int i = 0; i < ribbon_->count(); ++i) {
        for (auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            if (NameOf(*button, ribbon_->tabText(i)) == wanted) {
                const bool usable = button->isEnabledTo(ribbon_);
                button->click();
                return usable;
            }
        }
    }
    if (name.find('.') == std::string::npos) {
        return false;
    }
    ExecuteRegistryCommand(wanted);
    return true;
}

bool DesktopWorkspace::WantsPicks() const {
    return ParameterDialog::Current() != nullptr;
}

void DesktopWorkspace::EditStep(const std::string& featureId) {
    EditFeature(QString::fromStdString(featureId));
}

void DesktopWorkspace::DeleteStep(const std::string& featureId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId)]() { DeleteFeature(id); });
}

void DesktopWorkspace::SuppressStep(const std::string& featureId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId)]() { ToggleSuppressed(id); });
}

void DesktopWorkspace::MoveStep(const std::string& featureId, const std::string& beforeId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId),
                                       before = QString::fromStdString(beforeId)]() { MoveInHistory(id, before); });
}

void DesktopWorkspace::SetAppearance(const std::string& presetId) {
    const QString id = QString::fromStdString(presetId);
    if (const int index = appearanceCombo_->findData(id); index >= 0) {
        appearanceCombo_->setCurrentIndex(index);
    }
    activeAppearanceId_ = id; // The list only has the usual ones for the chosen material.
    if (viewport_) {
        viewport_->ApplyAppearancePreset(presetId);
    }
    UpdateDocumentTitle();
}

} // namespace spark3d::ui::desktop
