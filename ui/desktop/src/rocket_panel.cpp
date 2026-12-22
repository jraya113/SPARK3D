#include "rocket_panel.hpp"

#include "rocket_lists.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using rocketry::Motor;

namespace {

/// Slower than this at the end of the rail, a gust of wind can tip the rocket.
constexpr double kSafeRailExitSpeed = 15.0;
constexpr double kSafeMargin = 1.0;
/// Above this, the rocket turns strongly into the wind.
constexpr double kLargeMargin = 3.0;
constexpr double kFastLanding = 8.0;
constexpr double kMotorPlay = 0.0005;

QString Fixed(double value, int decimals) {
    return QString::number(value, 'f', decimals);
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
    return RocketPanel::tr(kNames[index]);
}
#endif

/// Motors come from any program, so a file can hold far more than a motor. Nobody needs that much.
constexpr qint64 kLargestMotorFile = 20 * 1024 * 1024;

} // namespace

RocketPanel::RocketPanel(const document::ICommandSession& session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("rocketPane"));
    setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("rocketScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("rocketContent"));
    scroll->setWidget(content);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(8, 8, 8, 8);

    rocketChoice_ = new QComboBox(content);
    rocketChoice_->setObjectName(QStringLiteral("rocketChoice"));
    connect(rocketChoice_, &QComboBox::activated, this, &RocketPanel::Refresh);
    column->addWidget(rocketChoice_);

    motorName_ = new QLabel(content);
    motorName_->setObjectName(QStringLiteral("rocketMotor"));
    motorName_->setWordWrap(true);
    column->addWidget(motorName_);
    auto* buttons = new QHBoxLayout;
    auto* choose = new QPushButton(tr("Choose..."), content);
    choose->setObjectName(QStringLiteral("chooseMotorButton"));
    choose->setToolTip(tr("Takes one of the motors that come with SPARK3D"));
    connect(choose, &QPushButton::clicked, this, &RocketPanel::ChooseMotor);
    auto* read = new QPushButton(tr("Read File..."), content);
    read->setObjectName(QStringLiteral("readMotorButton"));
    read->setToolTip(tr("Takes the thrust of a motor from a RASP (.eng) or RockSim (.rse) file, "
                        "such as those on thrustcurve.org"));
    removeMotor_ = new QPushButton(tr("Remove"), content);
    removeMotor_->setObjectName(QStringLiteral("removeMotorButton"));
    buttons->addWidget(choose);
    buttons->addWidget(read);
    buttons->addWidget(removeMotor_);
    buttons->addStretch();
    column->addLayout(buttons);
    connect(read, &QPushButton::clicked, this, &RocketPanel::AskForMotorFile);
    connect(removeMotor_, &QPushButton::clicked, this,
            [this]() { ChangeSetup([](rocketry::FlightSetup& s) { s.motor.reset(); }); });

    auto* launch = new QFormLayout;
    const auto length = [&](const char* name, const QString& label, double least, double most, int decimals) {
        auto* field = new QDoubleSpinBox(content);
        field->setObjectName(QLatin1String(name));
        field->setRange(least, most);
        field->setDecimals(decimals);
        field->setSuffix(tr(" m"));
        field->setKeyboardTracking(false);
        launch->addRow(label, field);
        return field;
    };
    rail_ = length("railLength", tr("Launch rail:"), 0.1, 100.0, 2);
    site_ = length("siteHeight", tr("Site above sea level:"), -400.0, 6000.0, 0);
    connect(rail_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { ChangeSetup([v](rocketry::FlightSetup& s) { s.railLength = v; }); });
    connect(site_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { ChangeSetup([v](rocketry::FlightSetup& s) { s.siteHeight = v; }); });
    column->addLayout(launch);

    results_ = new QWidget(content);
    auto* form = new QFormLayout(results_);
    form->setContentsMargins(0, 8, 0, 0);
    AddValue(form, "rocketLength", tr("Length:"), {});
    AddValue(form, "rocketDiameter", tr("Largest diameter:"), {});
    AddValue(form, "rocketMass", tr("Weight:"), tr("With the motor before launch, when one is chosen"));
    AddValue(form, "rocketBalance", tr("Balance point:"), tr("Center of gravity, from the tip of the nose"));
    AddValue(form, "rocketPressure", tr("Pressure point:"), tr("Center of pressure, from the tip of the nose"));
    AddValue(form, "rocketStability", tr("Stability:"),
             tr("How far the pressure point lies behind the balance point, in body diameters. 1 to 2 is the usual aim"));
    AddValue(form, "rocketHeight", tr("Height:"), tr("Above the launch site, straight up and without wind"));
    AddValue(form, "rocketSpeed", tr("Top speed:"), {});
    AddValue(form, "rocketRailExit", tr("Speed off the rail:"), {});
    AddValue(form, "rocketDelay", tr("Best ejection delay:"), tr("Seconds from burnout to the highest point"));
    AddValue(form, "rocketDescent", tr("Landing speed:"), tr("With every parachute open"));
    column->addWidget(results_);

    notes_ = new QLabel(content);
    notes_->setObjectName(QStringLiteral("rocketNotes"));
    notes_->setWordWrap(true);
    column->addWidget(notes_);
    BuildWind(content, column);
    column->addStretch();
    setMinimumWidth(270);
    ShowSetup();
    Refresh();
}

void RocketPanel::BuildWind(QWidget* content, QVBoxLayout* column) {
    auto* box = new QWidget(content);
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 12, 0, 0);
    using Setup = rocketry::FlightSetup;
    const auto field = [&](const char* name, const QString& label, double most, const QString& unit, const QString& tip,
                           double Setup::*value) {
        auto* number = new QDoubleSpinBox(box);
        number->setObjectName(QLatin1String(name));
        number->setRange(0.0, most);
        number->setDecimals(1);
        number->setSuffix(unit);
        number->setToolTip(tip);
        number->setKeyboardTracking(false);
        form->addRow(label, number);
        connect(number, &QDoubleSpinBox::valueChanged, this,
                [this, value](double v) { ChangeSetup([value, v](Setup& s) { s.*value = v; }); });
        return number;
    };
    wind_ = field("windSpeed", tr("Wind:"), 40.0, tr(" m/s"), tr("The same at every height"), &Setup::windSpeed);
    windFrom_ = field("windFrom", tr("Wind from:"), 360.0, tr("°"), tr("0 is north, 90 is east"), &Setup::windFrom);
    tilt_ = field("railTilt", tr("Rail tilt:"), 45.0, tr("°"), tr("From straight up"), &Setup::railTilt);
    tiltTo_ = field("railDirection", tr("Rail leans to:"), 360.0, tr("°"), tr("0 is north, 90 is east"),
                    &Setup::railDirection);
    delay_ = new QDoubleSpinBox(box);
    delay_->setObjectName(QStringLiteral("ejectionDelay"));
    delay_->setRange(-0.1, 60.0);
    delay_->setDecimals(1);
    delay_->setSuffix(tr(" s"));
    delay_->setSpecialValueText(tr("At the top"));
    delay_->setToolTip(tr("Seconds from burnout until the parachute opens"));
    delay_->setKeyboardTracking(false);
    form->addRow(tr("Parachute opens:"), delay_);
    connect(delay_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        ChangeSetup([v](Setup& s) { s.ejectionDelay = v < 0.0 ? std::nullopt : std::optional(v); });
    });
    fly_ = new QPushButton(tr("Fly in the Wind"), box);
    fly_->setObjectName(QStringLiteral("flyRocketButton"));
    fly_->setToolTip(tr("Calculates the whole flight from the rail to the ground"));
    connect(fly_, &QPushButton::clicked, this, &RocketPanel::FlyInWind);
    form->addRow(fly_);
    flown_ = new QLabel(box);
    flown_->setObjectName(QStringLiteral("rocketFlown"));
    flown_->setWordWrap(true);
    flown_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(flown_);
    play_ = new QPushButton(tr("Show in 3D"), box);
    play_->setObjectName(QStringLiteral("playRocketButton"));
    play_->setToolTip(tr("Plays the flight in the 3D view, with graphs"));
    play_->hide();
    connect(play_, &QPushButton::clicked, this, &RocketPanel::PlayRequested);
    form->addRow(play_);
    column->addWidget(box);
#ifndef SPARK3D_HAS_ROCKET_FLIGHT
    box->hide(); // This build has no flight engine.
#endif
}

void RocketPanel::FlyInWind() {
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    if (!fly_->isEnabled()) {
        return;
    }
    rocketry::RocketLaunch launch;
    launch.site = setup_.Conditions();
    launch.windSpeed = setup_.windSpeed;
    launch.windFrom = setup_.windFrom;
    launch.railTilt = setup_.railTilt;
    launch.railDirection = setup_.railDirection;
    launch.ejectionDelay = setup_.ejectionDelay;
    launch.parachuteDragArea = parachuteArea_;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const auto result = rocketry::FlyRocket(rocket.design, *setup_.motor, launch);
    QApplication::restoreOverrideCursor();
    if (!result) {
        flown_->setText(QString::fromStdString(result.error));
        return;
    }
    const auto& flight = result.value;
    QStringList lines;
    lines << tr("Highest point: %1 m after %2 s").arg(Fixed(flight.apogee, 0), Fixed(flight.apogeeTime, 1));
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
    flown_->setText(lines.join(QLatin1Char('\n')));
#ifdef SPARK3D_HAS_AIRCRAFT // Which brings the player
    play_->setVisible(flight.liftsOff && flight.record.size() > 1);
#endif
    emit FlightOutdated(); // The one before
    flight_ = flight;
#endif
}

std::vector<std::string> RocketPanel::Bodies() const {
    std::vector<std::string> bodies;
    if (rockets_.empty()) {
        return bodies;
    }
    const auto& parts = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].featureIds;
    for (const auto& feature : session_.ListFeatures()) {
        if (feature.outputBodyId.empty() || std::ranges::find(parts, feature.id) == parts.end()) {
            continue;
        }
        // A set of fins has more bodies, such as body_3.fin2.
        for (const auto& body : session_.ListBodies()) {
            if (body.id == feature.outputBodyId || body.id.starts_with(feature.outputBodyId + ".")) {
                bodies.push_back(body.id);
            }
        }
    }
    return bodies;
}

kernel::Vec3 RocketPanel::Center() const {
    if (rockets_.empty() || !setup_.motor) {
        return {};
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const Motor& motor = *setup_.motor;
    auto mass = rocketry::EmptyMass(rocket.design);
    mass.Add(rocketry::CylinderMass(motor.totalMass, rocket.design.motorAftPosition - motor.length, motor.length,
                                    0.5 * motor.diameter));
    return {rocket.tip.x, rocket.tip.y, rocket.tip.z - 1000.0 * mass.centerOfGravity};
}

void RocketPanel::AddValue(QFormLayout* form, const char* name, const QString& label, const QString& tip) {
    auto* value = new QLabel(results_);
    value->setObjectName(QLatin1String(name));
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* text = new QLabel(label, results_);
    text->setToolTip(tip);
    value->setToolTip(tip);
    form->addRow(text, value);
    values_[name] = value;
}

void RocketPanel::SetValue(const char* name, const QString& value) {
    values_.at(name)->setText(value.isEmpty() ? QStringLiteral("-") : value);
}

std::string RocketPanel::SetupText() const {
    auto text = rocketry::WriteFlightSetup(setup_);
    return text == rocketry::WriteFlightSetup(rocketry::FlightSetup{}) ? std::string() : text;
}

void RocketPanel::SetSetupText(const std::string& text) {
    setup_ = rocketry::ReadFlightSetup(text);
    ShowSetup();
    Refresh();
}

void RocketPanel::ChangeSetup(const std::function<void(rocketry::FlightSetup&)>& change) {
    change(setup_);
    ShowSetup();
    Refresh();
    emit SetupChanged();
}

void RocketPanel::ShowSetup() {
    const QSignalBlocker quietRail(rail_);
    const QSignalBlocker quietSite(site_);
    rail_->setValue(setup_.railLength);
    site_->setValue(setup_.siteHeight);
    const auto show = [](QDoubleSpinBox* field, double value) {
        const QSignalBlocker quiet(field);
        field->setValue(value);
    };
    show(wind_, setup_.windSpeed);
    show(windFrom_, setup_.windFrom);
    show(tilt_, setup_.railTilt);
    show(tiltTo_, setup_.railDirection);
    show(delay_, setup_.ejectionDelay.value_or(delay_->minimum()));
    removeMotor_->setVisible(setup_.motor.has_value());
    if (!setup_.motor) {
        motorName_->setText(tr("No motor chosen"));
        return;
    }
    const Motor& motor = *setup_.motor;
    motorName_->setText(tr("Motor: %1 (%2)\nClass %3, %4 Ns, %5 s, %6 × %7 mm")
                            .arg(QString::fromStdString(motor.name), QString::fromStdString(motor.manufacturer),
                                 MotorClass(motor), Fixed(motor.TotalImpulse(), 1),
                                 Fixed(motor.BurnTime(), 1), Fixed(1000.0 * motor.diameter, 0),
                                 Fixed(1000.0 * motor.length, 0)));
}

void RocketPanel::ChooseMotor() {
    double largest = 0.0;
    if (!rockets_.empty()) {
        const auto& design = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].design;
        largest = design.motorMountDiameter > 0.0 ? design.motorMountDiameter + kMotorPlay : 0.0;
    }
    if (const Motor* motor = ChooseReadyMotor(this, largest)) {
        ChangeSetup([motor](rocketry::FlightSetup& s) { s.motor = *motor; });
    }
}

void RocketPanel::AskForMotorFile() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Read Motor File"), QString(),
                                                      tr("Motor Files (*.eng *.rse)"));
    if (!file.isEmpty()) {
        ReadMotorFile(file);
    }
}

void RocketPanel::ReadMotorFile(const QString& file) {
    const QString name = QFileInfo(file).fileName();
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly) || input.size() > kLargestMotorFile) {
        QMessageBox::warning(this, tr("Read Motor File"), tr("%1 can't be read.").arg(name));
        return;
    }
    const std::string text = input.readAll().toStdString();
    const bool isRockSim = QFileInfo(file).suffix().compare(QStringLiteral("rse"), Qt::CaseInsensitive) == 0;
    auto found = isRockSim ? rocketry::ReadRockSimMotors(text) : rocketry::ReadRaspMotors(text);
    if (found.motors.empty()) {
        const QString why = found.problems.empty() ? QString() : QString::fromStdString(found.problems.front());
        QMessageBox::warning(this, tr("Read Motor File"), tr("%1 holds no motor that can be used. %2").arg(name, why));
        return;
    }
    std::size_t index = 0;
    if (found.motors.size() > 1) {
        QStringList names;
        for (const Motor& m : found.motors) {
            names << QStringLiteral("%1. %2 (%3)")
                         .arg(names.size() + 1)
                         .arg(QString::fromStdString(m.name), QString::fromStdString(m.manufacturer));
        }
        bool ok = false;
        const QString chosen = QInputDialog::getItem(this, tr("Read Motor File"), tr("Motor:"), names, 0, false, &ok);
        if (!ok) {
            return;
        }
        index = static_cast<std::size_t>(std::max<qsizetype>(0, names.indexOf(chosen)));
    }
    ChangeSetup([&](rocketry::FlightSetup& s) { s.motor = std::move(found.motors[index]); });
}

void RocketPanel::Refresh() {
    const QString before = rocketChoice_->currentData().toString();
    rockets_ = document::RocketsOf(session_.ListFeatures());
    {
        const QSignalBlocker quiet(rocketChoice_);
        rocketChoice_->clear();
        for (const auto& rocket : rockets_) {
            rocketChoice_->addItem(QString::fromStdString(rocket.name), QString::fromStdString(rocket.noseFeatureId));
        }
        rocketChoice_->setCurrentIndex(std::max(0, rocketChoice_->findData(before)));
    }
    rocketChoice_->setVisible(rockets_.size() > 1);
    fly_->setEnabled(false);
    flown_->clear(); // It was about the rocket before the change.
    play_->hide();
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    flight_.reset();
#endif
    emit FlightOutdated();
    results_->setVisible(!rockets_.empty());
    if (rockets_.empty()) {
        notes_->setText(tr("There is no rocket yet. Start one with Nose Cone in the Rocket tab."));
        return;
    }
    ShowRocket(rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())]);
}

void RocketPanel::ShowRocket(const document::Rocket& rocket) {
    for (const auto& [name, label] : values_) {
        label->setText(QStringLiteral("-"));
    }
    const auto& design = rocket.design;
    SetValue("rocketLength", tr("%1 mm").arg(Fixed(1000.0 * design.BodyLength(), 0)));
    SetValue("rocketDiameter", tr("%1 mm").arg(Fixed(2000.0 * design.MaxRadius(), 1)));
    if (const auto problems = design.Problems(); !problems.empty()) {
        QStringList lines;
        for (const auto& problem : problems) {
            lines << QString::fromStdString(problem);
        }
        notes_->setText(lines.join(QLatin1Char('\n')));
        return;
    }

    QStringList notes;
    auto mass = rocketry::EmptyMass(design);
    const double emptyMass = mass.mass;
    // Without a motor mount, the motor sits in the last body tube.
    const bool hasRoom = design.motorMountDiameter > 0.0;
    bool canFly = false;
    if (!setup_.motor) {
        notes << tr("The weight and the balance point are without a motor. Choose a motor to see the flight.");
    } else if (!hasRoom) {
        notes << tr("Add a body tube for the motor to see the flight.");
    } else if (setup_.motor->diameter > design.motorMountDiameter + kMotorPlay) {
        notes << tr("The motor is too thick for its tube: %1 mm, and the tube takes %2 mm.")
                     .arg(Fixed(1000.0 * setup_.motor->diameter, 1), Fixed(1000.0 * design.motorMountDiameter, 1));
    } else {
        canFly = true;
        const Motor& motor = *setup_.motor;
        mass.Add(rocketry::CylinderMass(motor.totalMass, design.motorAftPosition - motor.length, motor.length,
                                        0.5 * motor.diameter));
    }

    const rocketry::RocketAerodynamics air(design);
    const double margin = rocketry::StabilityMargin(air, mass.centerOfGravity);
    SetValue("rocketMass", tr("%1 g").arg(Fixed(1000.0 * mass.mass, 1)));
    SetValue("rocketBalance", tr("%1 mm").arg(Fixed(1000.0 * mass.centerOfGravity, 0)));
    SetValue("rocketPressure", tr("%1 mm").arg(Fixed(1000.0 * air.Normal(0.3).centerOfPressure, 0)));
    SetValue("rocketStability", tr("%1 diameters").arg(Fixed(margin, 2)));
    if (margin < 0.0) {
        notes << tr("The rocket is unstable and would tumble. Use larger fins, move them back, or add weight to the nose.");
    } else if (margin < kSafeMargin) {
        notes << tr("The stability is below 1 diameter. Use larger fins or add weight to the nose.");
    } else if (canFly && margin > kLargeMargin) { // The motor still moves the balance point back.
        notes << tr("The stability is above 3 diameters, so the rocket turns into the wind.");
    }

    if (canFly) {
        const Motor& motor = *setup_.motor;
        const auto flight = rocketry::EstimateVerticalFlight(design, motor, setup_.Conditions());
        if (!flight.liftsOff) {
            notes << tr("The motor is too weak to lift the rocket.");
        } else {
            fly_->setEnabled(true);
            SetValue("rocketHeight", tr("%1 m").arg(Fixed(flight.apogee, 0)));
            SetValue("rocketSpeed", tr("%1 m/s (Mach %2)").arg(Fixed(flight.maxSpeed, 0), Fixed(flight.maxMach, 2)));
            SetValue("rocketRailExit", tr("%1 m/s").arg(Fixed(flight.railExitSpeed, 1)));
            QString delay = tr("%1 s").arg(Fixed(flight.IdealDelay(), 1));
            if (!motor.delays.empty()) {
                const double nearest = *std::ranges::min_element(motor.delays, {}, [&](double d) {
                    return std::abs(d - flight.IdealDelay());
                });
                delay += tr(" (nearest: %1 s)").arg(nearest);
            }
            SetValue("rocketDelay", delay);
            if (flight.railExitSpeed < kSafeRailExitSpeed) {
                notes << tr("The rocket leaves the rail slower than %1 m/s, so wind can tip it. "
                            "Use a longer rail or a stronger motor.").arg(kSafeRailExitSpeed);
            }
        }
    }

    // All canopies open at once act like one with the sum of their areas.
    double area = 0.0;
    for (const auto& chute : rocket.parachutes) {
        area += chute.dragCoefficient * chute.diameter * chute.diameter;
    }
    parachuteArea_ = 0.25 * std::numbers::pi * area;
    if (area > 0.0) {
        const double landing = emptyMass + (canFly ? setup_.motor->Mass(setup_.motor->BurnTime()) : 0.0);
        const double density = rocketry::StandardAir(setup_.siteHeight).density;
        const double speed = rocketry::DescentSpeed(landing, std::sqrt(area), 1.0, density);
        SetValue("rocketDescent", tr("%1 m/s").arg(Fixed(speed, 1)));
        if (speed > kFastLanding) {
            notes << tr("It lands faster than %1 m/s and may break. Use a larger parachute.").arg(kFastLanding);
        }
    } else {
        notes << tr("There is no parachute yet.");
    }
    notes_->setText(notes.join(QStringLiteral("\n\n")));
}

} // namespace spark3d::ui::desktop
