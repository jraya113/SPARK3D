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
class QScrollArea;
class QVBoxLayout;

namespace spark3d::document {
class ICommandSession;
}

namespace spark3d::ui::desktop {

/// The load on one fin at the highest speed of the flight.
struct FinLoad {
    std::string name;
    std::string bodyId;
    kernel::Vec3 axis{};      ///< A point on the axis of the body that the fin stands on, in the model.
    std::string material;     ///< In the material library. Empty when it has none that fits.
    double force = 0.0;       ///< To the side, in newton.
    double speed = 0.0;       ///< In m/s at the launch site
};

/// The angle between the fin and the air that this load is for, in degrees.
inline constexpr double kFinLoadAngle = 5.0;

/// The wind for a study of the air around a rocket.
struct RocketWind {
    std::string rocketId; ///< Its nose cone feature
    std::string name;
    std::string noseBodyId;
    double speed = 0.0;     ///< In m/s
    double density = 0.0;   ///< Of the air at the launch site, in kg/m3
    double viscosity = 0.0; ///< In Pa s
    double drag = 0.0;      ///< By the quick estimate, in newton
};

/// Faster air is squeezed together, which such a study leaves out.
inline constexpr double kFastestStudyWind = 80.0;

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
    /// The load on a set of fins. Asks which one when there are several. Nothing when the user
    /// cancels, or without fins or a flight.
    [[nodiscard]] std::optional<FinLoad> ChooseFin();
    /// The wind at its highest speed, but no more than `kFastestStudyWind`. Nothing while the rocket
    /// has a problem.
    [[nodiscard]] std::optional<RocketWind> StudyWind() const;
    /// Opens the window that flies the rocket many times.
    void ShowLandingMap();

    /// Shows everything in a command panel until the user closes it, as the tablet needs it. What
    /// belongs to the desktop is left out: playing a flight and preparing a study.
    void RunInCommandPanel();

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
    void StrengthRequested();
    void AirflowRequested();
    /// The last flight no longer belongs to the rocket.
    void FlightOutdated();

private:
    void ChooseMotor();
    void LookUpMotorOnline();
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
    /// In the unit of the document
    [[nodiscard]] QString LengthOf(double meters, int decimals) const;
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
    QPushButton* strength_ = nullptr;
    QPushButton* airflow_ = nullptr;
    QLabel* flown_ = nullptr;
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    std::optional<rocketry::RocketFlight> flight_;
#endif
    QWidget* results_ = nullptr;
    QLabel* notes_ = nullptr;
    QLabel* stagesLabel_ = nullptr;
    std::map<std::string, QLabel*> values_;
    QScrollArea* scroll_ = nullptr;
    bool inCommandPanel_ = false;
};

} // namespace spark3d::ui::desktop
