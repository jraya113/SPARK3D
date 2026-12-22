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
    /// Opens the window that flies the rocket many times.
    void ShowLandingMap();

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    /// The last flight, as long as nothing has changed since.
    [[nodiscard]] const std::optional<rocketry::RocketFlight>& Flight() const { return flight_; }
#endif
    /// The bodies of the rocket that flies, or only those of one stage, counted from the nose.
    [[nodiscard]] std::vector<std::string> Bodies(std::optional<int> stage = {}) const;
    /// The bodies of one group of side boosters.
    [[nodiscard]] std::vector<std::string> SideBodies(int side) const;
    /// Its center of gravity at the launch, in the model.
    [[nodiscard]] kernel::Vec3 Center() const;

signals:
    void SetupChanged();
    void PlayRequested();
    /// The last flight no longer belongs to the rocket.
    void FlightOutdated();

private:
    void ChooseMotor();
    void TakeMotor(std::optional<rocketry::Motor> motor);
    [[nodiscard]] std::vector<std::string> BodiesOf(const std::function<bool(std::size_t)>& wanted) const;
    /// Nothing while the document has no rocket.
    [[nodiscard]] const rocketry::RocketDesign* Design() const;
    /// The stage that the motor buttons work on, counted from the nose. The groups of side boosters
    /// follow the stages.
    [[nodiscard]] int Stage() const;
    [[nodiscard]] int StageCount() const;
    [[nodiscard]] int SideCount() const;
    /// The group of side boosters that the motor buttons work on, or -1.
    [[nodiscard]] int Side() const { return Stage() < StageCount() ? -1 : Stage() - StageCount(); }
    [[nodiscard]] QString StageName(int stage) const;
    [[nodiscard]] QString SideName(int side) const;
    [[nodiscard]] rocketry::MotorMount MountHere() const;
    /// The settings of the lower stage or the side boosters that are chosen.
    [[nodiscard]] rocketry::FlightSetup::Stage& StageOf(rocketry::FlightSetup& setup) const;
    /// What keeps the motors from flying this rocket. Empty when all fit.
    [[nodiscard]] QString MotorProblem(const rocketry::RocketDesign& design) const;
    void AskForMotorFile();
    void ChangeSetup(const std::function<void(rocketry::FlightSetup&)>& change);
    void ShowSetup();
    void ShowRocket(const document::Rocket& rocket);
    void BuildWind(QWidget* content, QVBoxLayout* column);
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    [[nodiscard]] rocketry::RocketLaunch Launch() const;
#endif
    void AddValue(QFormLayout* form, const char* name, const QString& label, const QString& tip);
    void SetValue(const char* name, const QString& value);

    const document::ICommandSession& session_;
    rocketry::FlightSetup setup_;
    std::vector<document::Rocket> rockets_;
    QComboBox* rocketChoice_ = nullptr;
    QComboBox* stageChoice_ = nullptr;
    QLabel* motorName_ = nullptr;
    QWidget* staging_ = nullptr; ///< The settings of a stage that drops off.
    QDoubleSpinBox* drop_ = nullptr;
    QDoubleSpinBox* light_ = nullptr;
    QLabel* lightLabel_ = nullptr;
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
    QPushButton* map_ = nullptr;
    QLabel* flown_ = nullptr;
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    std::optional<rocketry::RocketFlight> flight_;
#endif
    QWidget* results_ = nullptr;
    QLabel* notes_ = nullptr;
    QLabel* stagesLabel_ = nullptr;
    std::map<std::string, QLabel*> values_;
};

} // namespace spark3d::ui::desktop
