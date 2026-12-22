#include "parameter_dialog.hpp"
#include "settings.hpp"

#include "spark3d/document/document_state.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

namespace spark3d::ui::desktop {

using document::LengthUnit;

namespace {

constexpr auto kInchesSetting = "newDocumentsInInches";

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

void DesktopWorkspace::UseUnitOfNewDocuments() {
    if (!Settings().value(QLatin1String(kInchesSetting), false).toBool() || !session_.ListFeatures().empty()) {
        return;
    }
    auto state = session_.ExportState();
    document::SetUnit(state, LengthUnit::Inch); // Not a step that Undo takes back
    static_cast<void>(session_.LoadState(state));
}

void DesktopWorkspace::ShowUnit() {
    unitButton_->setText(QString::fromLatin1(document::SymbolOf(Unit())) + QStringLiteral(" | ") + tr("deg"));
}

} // namespace spark3d::ui::desktop
