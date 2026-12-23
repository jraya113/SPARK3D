#include "parameter_dialog.hpp"
#include "settings.hpp"

#include "spark3d/document/document_state.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QRadioButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

using document::LengthUnit;

namespace {

constexpr auto kInchesSetting = "newDocumentsInInches"; // Also what was chosen last

} // namespace

LengthUnit DesktopWorkspace::Unit() const {
    return document::UnitOf(session_);
}

void DesktopWorkspace::OnDocumentUnits() {
    ParameterDialog panel(tr("Document Units"), this);
    auto* unit = panel.AddChoice(QStringLiteral("unit"), tr("Lengths:"), {tr("Millimeters"), tr("Inches")});
    unit->setCurrentIndex(static_cast<int>(Unit()));
    auto* always = panel.AddCheck(QStringLiteral("newDocuments"), tr("Also for new documents"), false);
    if (!panel.Run()) {
        return;
    }
    const auto chosen = static_cast<LengthUnit>(unit->currentIndex());
    if (always->isChecked()) {
        Settings().setValue(QLatin1String(kInchesSetting), chosen == LengthUnit::Inch);
    }
    if (chosen != Unit()) {
        Report(document::SetUnit(session_, chosen),
               chosen == LengthUnit::Inch ? tr("Lengths are in inches now.") : tr("Lengths are in millimeters now."));
    }
}

bool DesktopWorkspace::AskForUnit(const QString& title) {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("newDocumentDialog"));
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Dimensions:"), &dialog));
    auto* metric = new QRadioButton(tr("Metric (millimeters)"), &dialog);
    metric->setObjectName(QStringLiteral("metric"));
    auto* inch = new QRadioButton(tr("Inch"), &dialog);
    inch->setObjectName(QStringLiteral("inch"));
    const bool wasInch = UnitOfNewDocuments() == LengthUnit::Inch;
    (wasInch ? inch : metric)->setChecked(true);
    layout->addWidget(metric);
    layout->addWidget(inch);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    RememberUnit(inch->isChecked() ? LengthUnit::Inch : LengthUnit::Millimeter);
    return true;
}

LengthUnit DesktopWorkspace::UnitOfNewDocuments() const {
    return Settings().value(QLatin1String(kInchesSetting), false).toBool() ? LengthUnit::Inch : LengthUnit::Millimeter;
}

void DesktopWorkspace::RememberUnit(LengthUnit unit) {
    Settings().setValue(QLatin1String(kInchesSetting), unit == LengthUnit::Inch);
}

void DesktopWorkspace::UseUnitOfNewDocuments() {
    const auto unit = UnitOfNewDocuments();
    if (unit == Unit() || !session_.ListFeatures().empty()) {
        return;
    }
    auto state = session_.ExportState();
    document::SetUnit(state, unit); // Not a step that Undo takes back
    static_cast<void>(session_.LoadState(state));
}

void DesktopWorkspace::ShowUnit() {
    unitButton_->setText(QString::fromLatin1(document::SymbolOf(Unit())) + QStringLiteral(" | ") + tr("deg"));
}

} // namespace spark3d::ui::desktop
