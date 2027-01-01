#include "rocket_texts.hpp"

#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>

#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::RocketPanel", text);
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
/// Faster than this through the air, an opening parachute can tear off.
constexpr double kFastEjection = 20.0;

/// The name of a direction, such as "north-east".
QString CompassName(double degrees) {
    static const std::array<const char*, 8> kNames{
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "north"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "north-east"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "east"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "south-east"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "south"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "south-west"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "west"),
        QT_TRANSLATE_NOOP("spark3d::ui::desktop::RocketPanel", "north-west")};
    const auto index = static_cast<std::size_t>(std::lround(degrees / 45.0) + 8) % kNames.size();
    return tr(kNames[index]);
}
#endif

} // namespace

QString Fixed(double value, int decimals) {
    return QString::number(value, 'f', decimals);
}

QString RocketLength(double meters, document::LengthUnit unit, int decimals) {
    return viewport::LengthText(1000.0 * meters, unit, decimals);
}

QString SideName(const rocketry::RocketDesign& design, int side) {
    const auto& group = design.sides[static_cast<std::size_t>(side)];
    return tr("%1 (%2)").arg(QString::fromStdString(group.name)).arg(group.count);
}

QString StageName(const rocketry::RocketDesign& design, int stage) {
    if (stage == 0) {
        return tr("Top stage");
    }
    return stage == design.StageCount() - 1 ? tr("Bottom stage") : tr("Stage %1 from the top").arg(stage + 1);
}

QString MotorProblem(const rocketry::FlightSetup& setup, const rocketry::RocketDesign& design, document::LengthUnit unit) {
    const int stages = design.StageCount();
    const int sides = static_cast<int>(design.sides.size());
    const bool several = stages + sides > 1;
    for (int i = 0; i < stages + sides; ++i) {
        const bool isSide = i >= stages;
        const rocketry::Motor* motor = isSide ? setup.SideMotor(i - stages) : setup.MotorOf(i);
        const double room = (isSide ? design.sides[static_cast<std::size_t>(i - stages)].design.MountOf(0) : design.MountOf(i)).diameter;
        QString problem;
        if (isSide && !motor) {
            continue; // They stay on.
        }
        if (!motor) {
            problem = stages > 1 ? tr("The weight and the balance point are without motors. "
                                   "Choose a motor for every stage to see the flight.")
                              : tr("The weight and the balance point are without a motor. Choose a motor to see the flight.");
        } else if (room <= 0.0) {
            problem = tr("Add a body tube for the motor to see the flight.");
        } else if (motor->diameter > room + kMotorPlay) {
            problem = tr("The motor is too thick for its tube: %1, and the tube takes %2.")
                          .arg(RocketLength(motor->diameter, unit, 1), RocketLength(room, unit, 1));
        }
        if (!problem.isEmpty()) {
            const QString name = isSide ? SideName(design, i - stages) : stages > 1 ? StageName(design, i) : tr("Rocket");
            return several ? name + QStringLiteral(": ") + problem : problem;
        }
    }
    return {};
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
QStringList FlightLines(const rocketry::RocketFlight& flight, const rocketry::RocketLaunch& launch,
                        const rocketry::RocketDesign& design, const rocketry::FlightSetup& setup) {
    QStringList lines;
    lines << tr("Highest point: %1 m after %2 s").arg(Fixed(flight.apogee, 0), Fixed(flight.apogeeTime, 1));
    for (std::size_t i = 0; i < flight.sideDrops.size(); ++i) {
        if (flight.sideDrops[i] && setup.SideMotor(static_cast<int>(i)) && design.sides[i].dropsOff) {
            lines << tr("%1 drop off after %2 s at %3 m")
                         .arg(SideName(design, static_cast<int>(i)), Fixed(flight.sideDrops[i]->first, 1),
                              Fixed(flight.sideDrops[i]->second, 0));
        }
    }
    for (std::size_t i = flight.drops.size(); i-- > 1;) {
        if (flight.drops[i]) {
            lines << tr("%1 drops off after %2 s at %3 m")
                         .arg(StageName(design, static_cast<int>(i)), Fixed(flight.drops[i]->first, 1),
                              Fixed(flight.drops[i]->second, 0));
        }
    }
    if (flight.landingTime) {
        const double degrees = std::atan2(flight.landingEast, flight.landingNorth) * 180.0 / std::numbers::pi;
        lines << (flight.LandingDistance() < 1.0
                      ? tr("Lands at the pad after %1 s").arg(Fixed(*flight.landingTime, 0))
                      : tr("Lands %1 m to the %2 after %3 s")
                            .arg(Fixed(flight.LandingDistance(), 0), CompassName(degrees), Fixed(*flight.landingTime, 0)));
    }
    if (launch.parachuteDragArea <= 0.0) {
        lines << tr("It has no parachute and falls to the ground.");
    } else if (flight.ejectionTime) {
        if (flight.ejectionSpeed > kFastEjection) {
            lines << tr("The parachute opens at %1 m/s and may tear off. Choose another delay.")
                         .arg(Fixed(flight.ejectionSpeed, 0));
        }
    } else {
        lines << tr("The parachute does not open before the ground. Choose a shorter delay.");
    }
    if (!flight.problem.empty()) {
        lines << QString::fromStdString(flight.problem);
    }
    return lines;
}
#endif

} // namespace spark3d::ui::desktop
