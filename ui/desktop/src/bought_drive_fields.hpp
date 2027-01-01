#pragma once

#include <QObject>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QSpinBox;

namespace spark3d::hobby {
struct Motor;
struct Propeller;
} // namespace spark3d::hobby

namespace spark3d::ui::desktop {

/// Fills the values of a battery, a motor and a propeller in Aircraft Data from the library of hobby parts. A value
/// that is typed afterwards turns the choice back to "Own values".
class BoughtDriveFields final : public QObject {
    Q_OBJECT

public:
    struct Boxes {
        QComboBox* batteryType;
        QSpinBox* cells;
        QDoubleSpinBox* cellVoltage;
        QDoubleSpinBox* capacity;
        QDoubleSpinBox* usablePart;
        QDoubleSpinBox* batteryResistance;
        QDoubleSpinBox* turnsPerVolt;
        QDoubleSpinBox* resistance;
        QDoubleSpinBox* noLoad;
        QDoubleSpinBox* mostCurrent;
        QDoubleSpinBox* propeller;
        QDoubleSpinBox* pitch;
        QSpinBox* blades;
    };
    /// Gives this weight in kg to each part with the name, and says whether there was one.
    using SetWeight = std::function<bool(const char* name, double kg)>;

    BoughtDriveFields(const Boxes& boxes, SetWeight setWeight, QObject* parent);

    // Each goes to the top of its group.
    void AddBattery(QFormLayout* form);
    void AddMotor(QFormLayout* form, bool airplane);
    void AddPropeller(QFormLayout* form);

private:
    struct Row {
        QComboBox* choice = nullptr;
        QLabel* note = nullptr;
    };
    static void Show(const Row& row, const QStringList& notes);
    Row AddRow(QFormLayout* form, const char* name);
    void Connect(const Row& row, const std::vector<QObject*>& boxes, const std::function<QStringList(int)>& fill);
    [[nodiscard]] QStringList FillBattery(int at);
    [[nodiscard]] QStringList FillMotor(int at);
    [[nodiscard]] QStringList FillPropeller(int at);
    /// Each also says what both weigh, so a new choice of one changes the note of the other.
    [[nodiscard]] QStringList NotesOfMotor();
    [[nodiscard]] QStringList NotesOfPropeller();
    /// The weights know a motor only together with its propeller.
    [[nodiscard]] QString WeighMotorAndPropeller();

    Boxes boxes_;
    SetWeight setWeight_;
    Row motorRow_;
    Row propellerRow_;
    const hobby::Motor* motor_ = nullptr; // Chosen now
    const hobby::Propeller* propeller_ = nullptr;
    bool filling_ = false;
};

} // namespace spark3d::ui::desktop
