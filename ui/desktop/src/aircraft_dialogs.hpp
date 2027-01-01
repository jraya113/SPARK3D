#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/aircraft/ready_designs.hpp"

#include <QDialog>

#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QListWidget;
class QSpinBox;
class QTableWidget;
class QTextBrowser;

namespace spark3d::ui::desktop {

class ValueBox;

/// Lists the aircraft to start from, with their authors and licenses.
class DesignsDialog final : public QDialog {
    Q_OBJECT

public:
    DesignsDialog(const std::vector<aircraft::ReadyDesign>& designs, QWidget* parent);

    /// The one that is marked, or null.
    [[nodiscard]] const aircraft::ReadyDesign* Chosen() const;

private:
    void ShowDetails();

    const std::vector<aircraft::ReadyDesign>& designs_;
    QListWidget* list_;
    QTextBrowser* details_;
};

/// Changes what an aircraft weighs and what drives it.
class AircraftDataDialog final : public QDialog {
    Q_OBJECT

public:
    AircraftDataDialog(const aircraft::ReadyDesign& design, document::LengthUnit unit, QWidget* parent);

    /// The new text of the design, once the user has accepted.
    [[nodiscard]] const std::string& Data() const { return data_; }

public slots:
    /// Stays open and says why when the values make no sense.
    void accept() override;

private:
    ValueBox* AddNumber(QFormLayout* form, const char* name, const QString& label, const QString& unit, double value, double least,
                              double most, int decimals);
    void AddMass(const aircraft::MassItem& item);
    [[nodiscard]] std::vector<aircraft::MassItem> Masses() const;
    void ShowSum();
    void AddBattery(QFormLayout* form);
    void AddPropeller(QFormLayout* form);
    /// The choice of bought parts at the top of each group.
    void AddLibrary(QFormLayout* battery, QFormLayout* motor, QFormLayout* propeller, bool airplane);
    /// For each part with this name, in kg. False when there is none.
    bool SetWeight(const QString& name, double kg);

    std::string data_;
    aircraft::DesignChange change_;
    std::vector<kernel::Vec3> sizes_; // Of the masses, which the table does not show
    document::LengthUnit unit_;
    QTableWidget* masses_;
    QLabel* sum_;
    QLabel* message_;
    QSpinBox* cells_;
    QComboBox* batteryType_;
    QDoubleSpinBox* cellVoltage_;
    QDoubleSpinBox* capacity_;
    QDoubleSpinBox* usablePart_;
    QDoubleSpinBox* batteryResistance_;
    QDoubleSpinBox* turnsPerVolt_;
    QDoubleSpinBox* resistance_;
    QDoubleSpinBox* noLoad_;
    QDoubleSpinBox* mostCurrent_;
    ValueBox* propeller_;
    ValueBox* pitch_;
    QSpinBox* blades_;
    QDoubleSpinBox* otherPower_;
    QDoubleSpinBox* cruise_ = nullptr; // Of an airplane
};

} // namespace spark3d::ui::desktop
