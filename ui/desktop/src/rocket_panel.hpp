#pragma once

#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
#include "spark3d/rocketry/rocket_flight.hpp"
#endif
#include "spark3d/rocketry/flight_setup.hpp"

#include <QWidget>

#include <functional>
#include <map>
#include <optional>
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

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    /// The last flight, as long as nothing has changed since.
    [[nodiscard]] const std::optional<rocketry::RocketFlight>& Flight() const { return flight_; }
#endif
    /// The bodies of the rocket that flies.
    [[nodiscard]] std::vector<std::string> Bodies() const;
    /// Its center of gravity at the launch, in the model.
    [[nodiscard]] kernel::Vec3 Center() const;

signals:
    void SetupChanged();
    void PlayRequested();
    /// The last flight no longer belongs to the rocket.
    void FlightOutdated();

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
    QPushButton* play_ = nullptr;
    QLabel* flown_ = nullptr;
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    std::optional<rocketry::RocketFlight> flight_;
#endif
    double parachuteArea_ = 0.0; ///< Drag coefficient times area, all together.
    QWidget* results_ = nullptr;
    QLabel* notes_ = nullptr;
    std::map<std::string, QLabel*> values_;
};

} // namespace spark3d::ui::desktop
