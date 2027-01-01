#include "rocket_texts.hpp"

#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::RocketPanel", text);
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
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

/// When the parachutes open, and what is wrong with that.
QStringList ParachuteLines(const rocketry::RocketFlight& flight, const rocketry::RocketLaunch& launch, const FlightUnits& units) {
    const auto& parachutes = launch.parachutes;
    if (parachutes.empty()) {
        return {tr("It has no parachute and falls to the ground.")};
    }
    const bool isAlone = parachutes.size() == 1;
    double first = flight.landingTime.value_or(0.0);
    for (const auto& opening : flight.openings) {
        first = opening ? std::min(first, opening->time) : first;
    }
    QStringList lines;
    for (std::size_t i = 0; i < parachutes.size(); ++i) {
        const QString name = isAlone ? tr("The parachute") : QString::fromStdString(parachutes[i].name);
        const bool waits = parachutes[i].opening == rocketry::ParachuteOpening::Charge && launch.ejectionDelay;
        const auto& opening = flight.openings[i];
        if (!opening) {
            lines << (waits ? tr("%1 does not open before the ground. Choose a shorter delay.").arg(name)
                            : tr("%1 does not open before the ground. Let it open earlier.").arg(name));
            continue;
        }
        if (!isAlone || parachutes[i].opening != rocketry::ParachuteOpening::Charge) {
            lines << tr("%1 opens after %2 s at %3, at a speed of %4")
                         .arg(name, Fixed(opening->time, 1), units.Height(opening->height), units.Speed(opening->speed));
        }
        if (opening->speed > (opening->time > first ? kFastLaterOpening : kFastOpening)) {
            lines << (waits ? tr("%1 opens at %2 and may tear off. Choose another delay.").arg(name, units.Speed(opening->speed))
                            : tr("%1 opens at %2 and may tear off. Let it open nearer to the top, or add a small one that opens there.")
                                  .arg(name, units.Speed(opening->speed)));
        }
    }
    return lines;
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
                        const rocketry::RocketDesign& design, const rocketry::FlightSetup& setup,
                        const FlightUnits& units) {
    QStringList lines;
    lines << tr("Highest point: %1 after %2 s").arg(units.Height(flight.apogee), Fixed(flight.apogeeTime, 1));
    for (std::size_t i = 0; i < flight.sideDrops.size(); ++i) {
        if (flight.sideDrops[i] && setup.SideMotor(static_cast<int>(i)) && design.sides[i].dropsOff) {
            lines << tr("%1 drop off after %2 s at %3")
                         .arg(SideName(design, static_cast<int>(i)), Fixed(flight.sideDrops[i]->first, 1),
                              units.Height(flight.sideDrops[i]->second));
        }
    }
    for (std::size_t i = flight.drops.size(); i-- > 1;) {
        if (flight.drops[i]) {
            lines << tr("%1 drops off after %2 s at %3")
                         .arg(StageName(design, static_cast<int>(i)), Fixed(flight.drops[i]->first, 1),
                              units.Height(flight.drops[i]->second));
        }
    }
    if (flight.landingTime) {
        const double degrees = std::atan2(flight.landingEast, flight.landingNorth) * 180.0 / std::numbers::pi;
        lines << (flight.LandingDistance() < 1.0
                      ? tr("Lands at the pad after %1 s").arg(Fixed(*flight.landingTime, 0))
                      : tr("Lands %1 to the %2 after %3 s")
                            .arg(units.Height(flight.LandingDistance()), CompassName(degrees), Fixed(*flight.landingTime, 0)));
    }
    lines << ParachuteLines(flight, launch, units);
    if (!flight.problem.empty()) {
        lines << QString::fromStdString(flight.problem);
    }
    return lines;
}
#endif

} // namespace spark3d::ui::desktop
