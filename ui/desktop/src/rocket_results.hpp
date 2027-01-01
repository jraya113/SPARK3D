#pragma once

#include "flight_units.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/flight_setup.hpp"

#include <QStringList>
#include <QWidget>

#include <map>
#include <optional>
#include <string>

class QFormLayout;
class QLabel;

namespace spark3d::rocketry {
struct MotorPlan;
struct VerticalFlight;
}

namespace spark3d::ui::desktop {

/// The list of sizes, weights and speeds of a rocket in the panel Rocket Flight.
class RocketResults final : public QWidget {
    Q_OBJECT
public:
    explicit RocketResults(QWidget* parent);

    struct Found {
        QStringList notes; ///< What the user should know or change
        bool canFly = false;
        bool hasFins = false;
    };
    /// Calculates and shows everything that needs no wind.
    Found Show(const document::Rocket& rocket, const rocketry::FlightSetup& setup, document::LengthUnit unit);

private:
    void AddValue(QFormLayout* form, const char* name, const QString& label, const QString& tip);
    void SetValue(const char* name, const QString& value);
    void ShowBalance(const rocketry::RocketDesign& design, double weight, double balance, bool canFly, QStringList& notes);
    void ShowFlight(const rocketry::RocketDesign& design, const rocketry::MotorPlan& motors,
                    const rocketry::VerticalFlight& flight, const rocketry::FlightSetup& setup, QStringList& notes);
    void ShowStages(const rocketry::RocketDesign& design, const rocketry::VerticalFlight& flight,
                    const rocketry::FlightSetup& setup, QStringList& notes);
    /// True when it has any fins.
    bool ShowFins(const rocketry::RocketDesign& design, const rocketry::MotorPlan* motors,
                  const rocketry::VerticalFlight* flight, const rocketry::FlightSetup& setup, QStringList& notes);
    void ShowTubes(const rocketry::RocketDesign& design, const rocketry::MotorPlan* motors,
                   const rocketry::VerticalFlight* flight, const rocketry::FlightSetup& setup, QStringList& notes);
    void ShowLanding(const document::Rocket& rocket, double landingWeight, const rocketry::FlightSetup& setup,
                     QStringList& notes);

    document::LengthUnit unit_ = document::LengthUnit::Millimeter;
    FlightUnits units_{unit_};
    std::map<std::string, QLabel*> values_;
    QLabel* stagesLabel_ = nullptr;
    QLabel* drogueLabel_ = nullptr;
};

} // namespace spark3d::ui::desktop
