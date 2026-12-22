#include "parameter_dialog.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSpinBox>

namespace spark3d::ui::desktop {

ParameterDialog::ParameterDialog(const QString& title, QWidget* parent)
    : QDialog(parent),
      form_(new QFormLayout(this)) {
    setWindowTitle(title);
}

QDoubleSpinBox* ParameterDialog::AddNumber(
    const QString& name,
    const QString& label,
    const QString& suffix,
    double value,
    double min,
    double max) {
    auto* spin = new QDoubleSpinBox(this);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setValue(value);
    spin->setSuffix(suffix);
    form_->addRow(label, spin);
    return spin;
}

QDoubleSpinBox* ParameterDialog::AddLength(
    const QString& name, const QString& label, double value, double min, double max) {
    return AddNumber(name, label, QStringLiteral(" mm"), value, min, max);
}

QDoubleSpinBox* ParameterDialog::AddAngle(
    const QString& name, const QString& label, double value, double min, double max) {
    return AddNumber(name, label, QStringLiteral(" deg"), value, min, max);
}

QDoubleSpinBox* ParameterDialog::AddRatio(
    const QString& name, const QString& label, double value, double min, double max) {
    auto* spin = AddNumber(name, label, {}, value, min, max);
    spin->setSingleStep(0.02);
    return spin;
}

QSpinBox* ParameterDialog::AddCount(
    const QString& name, const QString& label, int value, int min, int max) {
    auto* spin = new QSpinBox(this);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setValue(value);
    form_->addRow(label, spin);
    return spin;
}

QComboBox* ParameterDialog::AddChoice(
    const QString& name, const QString& label, const QStringList& items) {
    auto* combo = new QComboBox(this);
    combo->setObjectName(name);
    combo->addItems(items);
    form_->addRow(label, combo);
    return combo;
}

bool ParameterDialog::Run() {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form_->addRow(buttons);
    return exec() == QDialog::Accepted;
}

} // namespace spark3d::ui::desktop
