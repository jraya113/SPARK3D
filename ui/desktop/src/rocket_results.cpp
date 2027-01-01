#include "rocket_results.hpp"

#include "rocket_texts.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/flutter.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/rocketry/tubes.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <QFormLayout>
#include <QLabel>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// Slower than this at the end of the rail, a gust of wind can tip the rocket.
constexpr double kSafeRailExitSpeed = 15.0;
constexpr double kSafeMargin = 1.0;
/// Above this, the rocket turns strongly into the wind.
constexpr double kLargeMargin = 3.0;
constexpr double kFastLanding = 8.0;

bool OpensLow(const rocketry::Parachute& parachute) {
    return parachute.opening == rocketry::ParachuteOpening::Height;
}

} // namespace

RocketResults::RocketResults(QWidget* parent) : QWidget(parent) {
    auto* form = new QFormLayout(this);
    form->setContentsMargins(0, 8, 0, 0);
    AddValue(form, "rocketLength", tr("Length:"), {});
    AddValue(form, "rocketDiameter", tr("Largest diameter:"), {});
    AddValue(form, "rocketMass", tr("Weight:"), tr("With the motor before launch, when one is chosen"));
    AddValue(form, "rocketBalance", tr("Balance point:"), tr("Center of gravity, from the tip of the nose"));
    AddValue(form, "rocketPressure", tr("Pressure point:"), tr("Center of pressure, from the tip of the nose"));
    AddValue(form, "rocketStability", tr("Stability:"),
             tr("How far the pressure point lies behind the balance point, in body diameters. 1 to 2 is the usual aim"));
    AddValue(form, "rocketStages", tr("Stages:"),
             tr("When and how high each stage drops off, and the stability of what is left"));
    AddValue(form, "rocketHeight", tr("Height:"), tr("Above the launch site, straight up and without wind"));
    AddValue(form, "rocketSpeed", tr("Top speed:"), {});
    AddValue(form, "rocketFlutter", tr("Fins flutter at:"),
             tr("At this speed the weakest fins start to swing by themselves and break. An estimate for firmly glued fins"));
    AddValue(form, "rocketTubes", tr("Body tubes hold:"),
             tr("The force along the tube at which the most loaded one buckles or is crushed, and how much of its strength the "
                "flight uses, with the air coming %1° from the side. An estimate for dry tubes without holes").arg(rocketry::kTubeLoadAngle));
    AddValue(form, "rocketRailExit", tr("Speed off the rail:"), {});
    AddValue(form, "rocketDelay", tr("Best ejection delay:"), tr("Seconds from the last burnout to the highest point"));
    AddValue(form, "rocketDrogue", tr("Speed on the way down:"), tr("Until the last parachute opens"));
    AddValue(form, "rocketDescent", tr("Landing speed:"), tr("With every parachute open"));
}

void RocketResults::AddValue(QFormLayout* form, const char* name, const QString& label, const QString& tip) {
    auto* value = new QLabel(this);
    value->setObjectName(QLatin1String(name));
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* text = new QLabel(label, this);
    text->setToolTip(tip);
    value->setToolTip(tip);
    form->addRow(text, value);
    values_[name] = value;
    if (std::string_view(name) == "rocketStages") {
        value->setWordWrap(true);
        stagesLabel_ = text;
    } else if (std::string_view(name) == "rocketDrogue") {
        drogueLabel_ = text;
    }
}

void RocketResults::SetValue(const char* name, const QString& value) {
    values_.at(name)->setText(value.isEmpty() ? QStringLiteral("-") : value);
}

RocketResults::Found RocketResults::Show(const document::Rocket& rocket, const rocketry::FlightSetup& setup,
                                         document::LengthUnit unit) {
    unit_ = unit;
    units_ = FlightUnits(unit);
    for (const auto& [name, label] : values_) {
        label->setText(QStringLiteral("-"));
    }
    const auto& design = rocket.design;
    SetValue("rocketLength", RocketLength(design.BodyLength(), unit_, 0));
    SetValue("rocketDiameter", RocketLength(2.0 * design.MaxRadius(), unit_, 1));
    Found found;
    if (const auto problems = design.Problems(); !problems.empty()) {
        for (const auto& problem : problems) {
            found.notes << QString::fromStdString(problem);
        }
        return found;
    }

    const QString motorProblem = MotorProblem(setup, design, unit_);
    const bool motorsFit = motorProblem.isEmpty();
    const auto motors = motorsFit ? setup.Plan(design) : std::nullopt;
    const auto empty = rocketry::EmptyMass(design);
    double weight = empty.mass;
    double balance = empty.centerOfGravity;
    double landingWeight = rocketry::StageMass(design, 0).mass;
    if (motors) {
        const rocketry::StagedRocket loaded(design, *motors);
        weight = loaded.Mass(0.0);
        balance = loaded.CenterOfGravity(0.0);
        landingWeight = loaded.Mass(loaded.LastBurnout());
    } else {
        found.notes << motorProblem;
    }
    ShowBalance(design, weight, balance, motorsFit, found.notes);
    for (int i = 0; i < static_cast<int>(design.sides.size()); ++i) {
        if (motorsFit && design.sides[static_cast<std::size_t>(i)].dropsOff && !setup.SideMotor(i)) {
            found.notes << tr("%1 have no motor, so they stay on the rocket. Choose them in the list above to give them one.").arg(SideName(design, i));
        }
    }
    const bool drops = design.StageCount() > 1 ||
                       std::ranges::any_of(design.sides, [](const auto& side) { return side.dropsOff; });
    values_.at("rocketStages")->setVisible(drops);
    stagesLabel_->setVisible(drops);
    std::optional<rocketry::VerticalFlight> flight;
    if (motors) {
        flight = rocketry::EstimateVerticalFlight(design, *motors, setup.Conditions());
        if (flight->liftsOff) {
            found.canFly = true;
            ShowFlight(design, *motors, *flight, setup, found.notes);
        } else {
            found.notes << tr("The motor is too weak to lift the rocket.");
            flight.reset();
        }
    }
    const auto* plan = flight ? &*motors : nullptr;
    const auto* flown = flight ? &*flight : nullptr;
    found.hasFins = ShowFins(design, plan, flown, setup, found.notes);
    ShowTubes(design, plan, flown, setup, found.notes);
    ShowLanding(rocket, landingWeight, setup, found.notes);
    return found;
}

void RocketResults::ShowBalance(const rocketry::RocketDesign& design, double weight, double balance, bool canFly,
                                QStringList& notes) {
    const rocketry::RocketAerodynamics air(design);
    const double margin = rocketry::StabilityMargin(air, balance);
    SetValue("rocketMass", tr("%1 g").arg(Fixed(1000.0 * weight, 1)));
    SetValue("rocketBalance", RocketLength(balance, unit_, 0));
    SetValue("rocketPressure", RocketLength(air.Normal(0.3).centerOfPressure, unit_, 0));
    SetValue("rocketStability", tr("%1 diameters").arg(Fixed(margin, 2)));
    if (margin < 0.0) {
        notes << tr("The rocket is unstable and would tumble. Use larger fins, move them back, or add weight to the nose.");
    } else if (margin < kSafeMargin) {
        notes << tr("The stability is below 1 diameter. Use larger fins or add weight to the nose.");
    } else if (canFly && margin > kLargeMargin) { // The motor still moves the balance point back.
        notes << tr("The stability is above 3 diameters, so the rocket turns into the wind.");
    }
}

void RocketResults::ShowStages(const rocketry::RocketDesign& design, const rocketry::VerticalFlight& flight,
                               const rocketry::FlightSetup& setup, QStringList& notes) {
    QStringList stages;
    for (int i = 0; i < static_cast<int>(flight.sides.size()); ++i) {
        const auto& side = flight.sides[static_cast<std::size_t>(i)];
        if (side.dropHeight <= 0.0 || !design.sides[static_cast<std::size_t>(i)].dropsOff || !setup.SideMotor(i)) {
            continue;
        }
        stages << tr("%1 drop off after %2 s at %3, then the stability is %4 diameters")
                      .arg(SideName(design, i), Fixed(side.times.drop, 1), units_.Height(side.dropHeight), Fixed(side.margin, 2));
        if (side.margin < kSafeMargin) {
            notes << tr("After %1 have dropped off, the stability is below 1 diameter. Use larger fins on the rocket itself.")
                         .arg(SideName(design, i));
        }
    }
    for (int i = design.StageCount() - 1; i > 0; --i) {
        const auto& stage = flight.stages[static_cast<std::size_t>(i)];
        const double left = flight.stages[static_cast<std::size_t>(i) - 1].margin;
        stages << tr("%1 drops off after %2 s at %3, then the stability is %4 diameters")
                      .arg(StageName(design, i), Fixed(stage.times.drop, 1), units_.Height(stage.dropHeight), Fixed(left, 2));
        if (left < kSafeMargin) {
            notes << tr("After %1 has dropped off, the stability is below 1 diameter. Use larger fins on the stage in front.")
                         .arg(StageName(design, i).toLower());
        }
    }
    SetValue("rocketStages", stages.join(QLatin1Char('\n')));
}

void RocketResults::ShowFlight(const rocketry::RocketDesign& design, const rocketry::MotorPlan& motors,
                               const rocketry::VerticalFlight& flight, const rocketry::FlightSetup& setup,
                               QStringList& notes) {
    ShowStages(design, flight, setup, notes);
    if (flight.turnsTooEarly) {
        notes << tr("The rocket stops rising before its last stage lights, so it would fly to the ground. Use shorter delays.");
    }
    SetValue("rocketHeight", units_.Height(flight.apogee));
    SetValue("rocketSpeed", tr("%1 (Mach %2)").arg(units_.Speed(flight.maxSpeed), Fixed(flight.maxMach, 2)));
    SetValue("rocketRailExit", units_.SlowSpeed(flight.railExitSpeed));
    QString delay = tr("%1 s").arg(Fixed(flight.IdealDelay(), 1));
    if (!motors.top.delays.empty()) {
        const double nearest = *std::ranges::min_element(motors.top.delays, {}, [&](double d) {
            return std::abs(d - flight.IdealDelay());
        });
        delay += tr(" (nearest: %1 s)").arg(nearest);
    }
    SetValue("rocketDelay", delay);
    if (flight.railExitSpeed < kSafeRailExitSpeed) {
        notes << tr("The rocket leaves the rail slower than %1, so wind can tip it. "
                    "Use a longer rail or a stronger motor.")
                     .arg(units_.Speed(kSafeRailExitSpeed));
    }
}

bool RocketResults::ShowFins(const rocketry::RocketDesign& design, const rocketry::MotorPlan* motors,
                             const rocketry::VerticalFlight* flight, const rocketry::FlightSetup& setup, QStringList& notes) {
    const auto fins = motors && flight ? rocketry::CheckFins(design, *motors, *flight, setup.Conditions())
                                       : rocketry::CheckFins(design, setup.Conditions());
    const rocketry::FinCheck* weakest = nullptr;
    bool isAnyUnknown = false;
    for (const auto& check : fins) {
        if (!check.flutterSpeed) {
            isAnyUnknown = true;
            continue;
        }
        // The lower stage may stand less but also fly slower, so the part of the limit counts first.
        if (!weakest || std::pair(check.share, -*check.flutterSpeed) > std::pair(weakest->share, -*weakest->flutterSpeed)) {
            weakest = &check;
        }
        if (check.share > rocketry::kSafeFlutterShare) {
            notes << (check.share >= 1.0
                          ? tr("%1 would flutter and break: the rocket flies faster than they can stand. "
                               "Make them thicker or shorter, or use a stiffer material.")
                          : tr("%1 come close to the speed at which they flutter and break. "
                               "Make them thicker or shorter, or use a stiffer material."))
                         .arg(QString::fromStdString(check.name));
        }
    }
    if (weakest) {
        SetValue("rocketFlutter", fins.size() > 1 ? tr("%1 (%2)").arg(units_.Speed(*weakest->flutterSpeed), QString::fromStdString(weakest->name))
                                                  : units_.Speed(*weakest->flutterSpeed));
    }
    if (isAnyUnknown) {
        notes << tr("The flutter speed of some fins is not known, because the stiffness of their material is not known.");
    }
    return !fins.empty();
}

void RocketResults::ShowTubes(const rocketry::RocketDesign& design, const rocketry::MotorPlan* motors,
                              const rocketry::VerticalFlight* flight, const rocketry::FlightSetup& setup, QStringList& notes) {
    const auto tubes = motors && flight ? rocketry::CheckTubes(design, *motors, *flight, setup.Conditions())
                                        : rocketry::CheckTubes(design);
    const rocketry::TubeCheck* softest = nullptr;
    for (const auto& check : tubes) {
        if (!check.strength) {
            continue;
        }
        if (!softest || std::pair(check.share, -check.strength->force) > std::pair(softest->share, -softest->strength->force)) {
            softest = &check;
        }
        if (check.share > rocketry::kSafeTubeShare) {
            notes << (check.share >= 1.0
                          ? tr("%1 would buckle in the flight. Use a thicker wall, a stiffer material or a weaker motor.")
                          : tr("%1 comes close to buckling in the flight. Use a thicker wall, a stiffer material or a weaker motor."))
                         .arg(QString::fromStdString(check.name));
        }
    }
    if (softest) {
        QString text = tr("%1 N").arg(Fixed(softest->strength->force, 0));
        if (tubes.size() > 1) {
            text += tr(" (%1)").arg(QString::fromStdString(softest->name));
        }
        if (softest->share > 0.0) {
            text += tr(", %1 % used").arg(Fixed(100.0 * softest->share, 0));
        }
        SetValue("rocketTubes", text);
    }
    if (std::ranges::any_of(tubes, [](const auto& check) { return !check.strength; })) {
        notes << tr("The strength of some body tubes is not known, because that of their material is not known.");
    }
}

void RocketResults::ShowLanding(const document::Rocket& rocket, double landingWeight, const rocketry::FlightSetup& setup,
                                QStringList& notes) {
    const auto parachutes = rocket.TopParachutes();
    const bool slowsDownTwice = std::ranges::any_of(parachutes, OpensLow);
    values_.at("rocketDrogue")->setVisible(slowsDownTwice);
    drogueLabel_->setVisible(slowsDownTwice);
    const double dragArea = rocket.ParachuteDragArea();
    if (dragArea <= 0.0) {
        notes << (rocket.design.StageCount() > 1 ? tr("There is no parachute in the top stage yet.") : tr("There is no parachute yet."));
        return;
    }
    // All canopies open at once act like one with the sum of their areas.
    const double density = rocketry::StandardAir(setup.siteHeight).density;
    const auto speedUnder = [&](double area) {
        return rocketry::DescentSpeed(landingWeight, std::sqrt(4.0 * area / std::numbers::pi), 1.0, density);
    };
    const double speed = speedUnder(dragArea);
    SetValue("rocketDescent", units_.SlowSpeed(speed));
    if (speed > kFastLanding) {
        notes << tr("It lands faster than %1 and may break. Use a larger parachute.").arg(units_.Speed(kFastLanding));
    }
    if (!slowsDownTwice) {
        return;
    }
    // Until the lowest one opens, the others carry the rocket.
    const rocketry::Parachute* lowest = nullptr;
    for (const auto& parachute : parachutes) {
        if (OpensLow(parachute) && (!lowest || parachute.height < lowest->height)) {
            lowest = &parachute;
        }
    }
    double early = 0.0;
    for (const auto& parachute : parachutes) {
        early += OpensLow(parachute) && parachute.height <= lowest->height ? 0.0 : parachute.dragArea;
    }
    const QString name = QString::fromStdString(lowest->name);
    if (early <= 0.0) {
        SetValue("rocketDrogue", tr("Falls freely"));
        notes << tr("No parachute opens at the top, so the rocket falls fast until %1 opens at %2. Add a small one that opens at the top.")
                     .arg(name, units_.Height(lowest->height));
        return;
    }
    const double before = speedUnder(early);
    SetValue("rocketDrogue", units_.SlowSpeed(before));
    if (before > kFastLaterOpening) {
        notes << tr("The rocket falls faster than %1 when %2 opens, which may tear it off. Use a larger parachute at the top.")
                     .arg(units_.Speed(kFastLaterOpening), name);
    }
}

} // namespace spark3d::ui::desktop
