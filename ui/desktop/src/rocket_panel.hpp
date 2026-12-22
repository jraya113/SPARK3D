#pragma once

#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/flight_setup.hpp"

#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace spark3d::document {
class ICommandSession;
}

namespace spark3d::ui::desktop {

/// Stability and expected flight of the document's rocket, kept up to date while it is designed.
/// Also holds the motor and the launch site, which are saved with the document.
class RocketPanel final : public QWidget {
    Q_OBJECT
public:
    RocketPanel(const document::ICommandSession& session, QWidget* parent);

    /// Calculates again from the features of the document.
    void Refresh();

    /// Empty while nothing was set.
    [[nodiscard]] std::string SetupText() const;
    void SetSetupText(const std::string& text);

    /// Takes a motor from a RASP or RockSim file, and asks which one when it holds several.
    void ReadMotorFile(const QString& file);

    /// Flies the rocket with the wind, the tilt of the rail and the parachute.
    void FlyInWind();

signals:
    void SetupChanged();

private:
    void ChooseMotor();
    void AskForMotorFile();
    void ChangeSetup(const std::function<void(rocketry::FlightSetup&)>& change);
    void ShowSetup();
    void ShowRocket(const document::Rocket& rocket);
    void BuildWind(QWidget* content, QVBoxLayout* column);
    void AddValue(QFormLayout* form, const char* name, const QString& label, const QString& tip);
    void SetValue(const char* name, const QString& value);

    const document::ICommandSession& session_;
    rocketry::FlightSetup setup_;
    std::vector<document::Rocket> rockets_;
    QComboBox* rocketChoice_ = nullptr;
    QLabel* motorName_ = nullptr;
    QPushButton* removeMotor_ = nullptr;
    QDoubleSpinBox* rail_ = nullptr;
    QDoubleSpinBox* site_ = nullptr;
    QDoubleSpinBox* wind_ = nullptr;
    QDoubleSpinBox* windFrom_ = nullptr;
    QDoubleSpinBox* tilt_ = nullptr;
    QDoubleSpinBox* tiltTo_ = nullptr;
    QDoubleSpinBox* delay_ = nullptr;
    QPushButton* fly_ = nullptr;
    QLabel* flown_ = nullptr;
    double parachuteArea_ = 0.0; ///< Drag coefficient times area, all together.
    QWidget* results_ = nullptr;
    QLabel* notes_ = nullptr;
    std::map<std::string, QLabel*> values_;
};

} // namespace spark3d::ui::desktop
