#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;

namespace spark3d::ui::desktop {

/// Small form dialog for the numbers and choices of one modeling command.
/// Every input has an object name, so tests can fill in the dialog a command opens.
class ParameterDialog final : public QDialog {
public:
    ParameterDialog(const QString& title, QWidget* parent);

    QDoubleSpinBox* AddLength(
        const QString& name, const QString& label, double value, double min, double max);
    QDoubleSpinBox* AddAngle(
        const QString& name, const QString& label, double value, double min, double max);
    QDoubleSpinBox* AddRatio(
        const QString& name, const QString& label, double value, double min, double max);
    QSpinBox* AddCount(const QString& name, const QString& label, int value, int min, int max);
    QComboBox* AddChoice(const QString& name, const QString& label, const QStringList& items);

    /// Shows the dialog and returns true when the user accepts it.
    [[nodiscard]] bool Run();

private:
    QDoubleSpinBox* AddNumber(
        const QString& name,
        const QString& label,
        const QString& suffix,
        double value,
        double min,
        double max);

    QFormLayout* form_ = nullptr;
};

} // namespace spark3d::ui::desktop
