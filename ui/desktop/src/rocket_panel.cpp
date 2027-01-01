#include "rocket_panel.hpp"

#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "rocket_lists.hpp"
#ifdef SPARK3D_HAS_MOTOR_LOOKUP
#include "motor_lookup.hpp"
#endif
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
#include "landing_map.hpp"
#endif
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/flutter.hpp"
#include "spark3d/rocketry/tubes.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"
#include "spark3d/ui/files/picked_address.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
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
#include <string_view>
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
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("rocketScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll_);
    auto* content = new QWidget(scroll_);
    content->setObjectName(QStringLiteral("rocketContent"));
    scroll_->setWidget(content);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(8, 8, 8, 8);

    rocketChoice_ = new QComboBox(content);
    rocketChoice_->setObjectName(QStringLiteral("rocketChoice"));
    connect(rocketChoice_, &QComboBox::activated, this, &RocketPanel::Refresh);
    column->addWidget(rocketChoice_);

    stageChoice_ = new QComboBox(content);
    stageChoice_->setObjectName(QStringLiteral("rocketStage"));
    stageChoice_->setToolTip(tr("Each stage has its own motor"));
    connect(stageChoice_, &QComboBox::activated, this, &RocketPanel::ShowSetup);
    column->addWidget(stageChoice_);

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
#ifdef SPARK3D_HAS_MOTOR_LOOKUP
    auto* lookUp = new QPushButton(tr("Look Up Online..."), content);
    lookUp->setObjectName(QStringLiteral("lookUpMotorButton"));
    lookUp->setToolTip(tr("Searches ThrustCurve.org for a motor and downloads its thrust"));
    connect(lookUp, &QPushButton::clicked, this, &RocketPanel::LookUpMotorOnline);
    column->addWidget(lookUp);
#endif
    connect(read, &QPushButton::clicked, this, &RocketPanel::AskForMotorFile);
    connect(removeMotor_, &QPushButton::clicked, this,
            [this]() { TakeMotor(std::nullopt); });

    staging_ = new QWidget(content);
    auto* staging = new QFormLayout(staging_);
    staging->setContentsMargins(0, 0, 0, 0);
    const auto delay = [&](const char* name, const QString& label, const QString& tip,
                           double rocketry::FlightSetup::Stage::*value) {
        auto* field = new QDoubleSpinBox(staging_);
        field->setObjectName(QLatin1String(name));
        field->setRange(0.0, 60.0);
        field->setDecimals(1);
        field->setSuffix(tr(" s"));
        field->setToolTip(tip);
        field->setKeyboardTracking(false);
        staging->addRow(label, field);
        connect(field, &QDoubleSpinBox::valueChanged, this, [this, value](double v) {
            ChangeSetup([&](rocketry::FlightSetup& s) { StageOf(s).*value = v; });
        });
        return field;
    };
    drop_ = delay("dropDelay", tr("Drops off after burnout:"), tr("Seconds from its burnout until this stage drops off"),
                  &rocketry::FlightSetup::Stage::dropDelay);
    light_ = delay("lightDelay", tr("Next stage lights after:"), tr("Seconds from the drop until the next motor lights"),
                   &rocketry::FlightSetup::Stage::lightDelay);
    lightLabel_ = qobject_cast<QLabel*>(staging->labelForField(light_));
    column->addWidget(staging_);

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
    AddValue(form, "rocketDescent", tr("Landing speed:"), tr("With every parachute open"));
    column->addWidget(results_);

    notes_ = new QLabel(content);
    notes_->setObjectName(QStringLiteral("rocketNotes"));
    notes_->setWordWrap(true);
    column->addWidget(notes_);
    strength_ = new QPushButton(tr("Check Fin Strength..."), content);
    strength_->setObjectName(QStringLiteral("finStrengthButton"));
    strength_->setToolTip(tr("Prepares a stress study of one fin at the highest speed, with the air coming %1° from the side")
                              .arg(kFinLoadAngle));
    connect(strength_, &QPushButton::clicked, this, &RocketPanel::StrengthRequested);
    column->addWidget(strength_);
    airflow_ = new QPushButton(tr("Detailed Airflow..."), content);
    airflow_->setObjectName(QStringLiteral("rocketAirflowButton"));
    airflow_->setToolTip(tr("Prepares a study of the air around the whole rocket, to check the quick estimate of its drag"));
    connect(airflow_, &QPushButton::clicked, this, &RocketPanel::AirflowRequested);
    column->addWidget(airflow_);
#ifndef SPARK3D_HAS_SIMULATION
    strength_->hide();
    airflow_->hide();
#endif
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
    delay_->setRange(0.0, 60.0); // Nobody opens a parachute at burnout, so 0 means the usual.
    delay_->setDecimals(1);
    delay_->setSuffix(tr(" s"));
    delay_->setSpecialValueText(tr("At the top"));
    delay_->setToolTip(tr("Seconds from burnout until the parachute opens. Type 0 to open it at the top"));
    delay_->setKeyboardTracking(false);
    form->addRow(tr("Parachute opens:"), delay_);
    connect(delay_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        ChangeSetup([v](Setup& s) { s.ejectionDelay = v <= 0.0 ? std::nullopt : std::optional(v); });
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
    play_ = new QPushButton(tr("Show in 3D"), box);
    play_->setObjectName(QStringLiteral("playRocketButton"));
    play_->setToolTip(tr("Plays the flight in the 3D view, with graphs"));
    play_->hide();
    connect(play_, &QPushButton::clicked, this, &RocketPanel::PlayRequested);
    map_ = new QPushButton(tr("Landing Map..."), box);
    map_->setObjectName(QStringLiteral("landingMapButton"));
    map_->setToolTip(tr("Flies the rocket many times with small differences, and shows where it may land"));
    connect(map_, &QPushButton::clicked, this, &RocketPanel::ShowLandingMap);
    form->addRow(map_);
    form->addRow(play_);
    form->addRow(flown_); // Last, so that no button moves when it gets its text.
    column->addWidget(box);
#ifndef SPARK3D_HAS_ROCKET_FLIGHT
    box->hide(); // This build has no flight engine.
#endif
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
rocketry::RocketLaunch RocketPanel::Launch() const {
    rocketry::RocketLaunch launch;
    launch.site = setup_.Conditions();
    launch.windSpeed = setup_.windSpeed;
    launch.windFrom = setup_.windFrom;
    launch.railTilt = setup_.railTilt;
    launch.railDirection = setup_.railDirection;
    launch.ejectionDelay = setup_.ejectionDelay;
    launch.parachuteDragArea = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].ParachuteDragArea();
    return launch;
}
#endif

void RocketPanel::ShowLandingMap() {
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    if (!map_->isEnabled()) {
        return;
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    LandingMapDialog dialog(rocket.design, *setup_.Plan(rocket.design), Launch(), this);
    dialog.exec();
#endif
}

void RocketPanel::RunInCommandPanel() {
    ParameterDialog panel(tr("Rocket Flight"), this);
    panel.OnlyClose();
    panel.FitWidth();
    inCommandPanel_ = true;
    std::vector<QWidget*> left;
    for (QWidget* button : {static_cast<QWidget*>(strength_), static_cast<QWidget*>(airflow_), static_cast<QWidget*>(play_)}) {
        if (!button->isHidden()) {
            button->hide();
            left.push_back(button);
        }
    }
    auto* content = scroll_->takeWidget(); // The panel scrolls by itself.
    panel.AddWidget(content);
    content->show();
    static_cast<void>(panel.Run());
    scroll_->setWidget(content); // Before the panel goes, which would take it along
    content->show();
    inCommandPanel_ = false;
    for (auto* button : left) {
        button->show();
    }
#if defined(SPARK3D_HAS_ROCKET_FLIGHT) && defined(SPARK3D_HAS_AIRCRAFT)
    play_->setVisible(flight_ && flight_->liftsOff && flight_->record.size() > 1);
#endif
}

void RocketPanel::FlyInWind() {
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    if (!fly_->isEnabled()) {
        return;
    }
    const auto launch = Launch();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const auto result = rocketry::FlyRocket(rocket.design, *setup_.Plan(rocket.design), launch);
    QApplication::restoreOverrideCursor();
    if (!result) {
        flown_->setText(QString::fromStdString(result.error));
        return;
    }
    const auto& flight = result.value;
    QStringList lines;
    lines << tr("Highest point: %1 m after %2 s").arg(Fixed(flight.apogee, 0), Fixed(flight.apogeeTime, 1));
    for (std::size_t i = 0; i < flight.sideDrops.size(); ++i) {
        if (flight.sideDrops[i] && setup_.SideMotor(static_cast<int>(i)) && rocket.design.sides[i].dropsOff) {
            lines << tr("%1 drop off after %2 s at %3 m")
                         .arg(SideName(static_cast<int>(i)), Fixed(flight.sideDrops[i]->first, 1),
                              Fixed(flight.sideDrops[i]->second, 0));
        }
    }
    for (std::size_t i = flight.drops.size(); i-- > 1;) {
        if (flight.drops[i]) {
            lines << tr("%1 drops off after %2 s at %3 m")
                         .arg(StageName(static_cast<int>(i)), Fixed(flight.drops[i]->first, 1),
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
    flown_->setText(lines.join(QLatin1Char('\n')));
#ifdef SPARK3D_HAS_AIRCRAFT // Which brings the player
    play_->setVisible(!inCommandPanel_ && flight.liftsOff && flight.record.size() > 1);
#endif
    emit FlightOutdated(); // The one before
    flight_ = flight;
#endif
}

std::optional<RocketWind> RocketPanel::StudyWind() const {
    if (rockets_.empty()) {
        return {};
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    if (!rocket.design.Problems().empty()) {
        return {};
    }
    const auto features = session_.ListFeatures();
    const auto nose = std::ranges::find(features, rocket.noseFeatureId, &document::FeatureNode::id);
    if (nose == features.end()) {
        return {};
    }
    RocketWind wind{rocket.noseFeatureId, rocket.name, nose->outputBodyId, kFastestStudyWind};
    if (const auto motors = setup_.Plan(rocket.design); motors && MotorProblem(rocket.design).isEmpty()) {
        const auto flight = rocketry::EstimateVerticalFlight(rocket.design, *motors, setup_.Conditions());
        if (flight.liftsOff) {
            wind.speed = std::min(wind.speed, flight.maxSpeed);
        }
    }
    const auto air = rocketry::StandardAir(setup_.siteHeight);
    wind.density = air.density;
    wind.viscosity = air.density * air.kinematicViscosity;
    const rocketry::RocketAerodynamics aerodynamics(rocket.design);
    wind.drag = 0.5 * air.density * wind.speed * wind.speed * aerodynamics.ReferenceArea() * aerodynamics.Drag(wind.speed, air).Total();
    return wind;
}

std::optional<FinLoad> RocketPanel::ChooseFin() {
    if (rockets_.empty()) {
        return {};
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const auto& design = rocket.design;
    const auto motors = setup_.Plan(design);
    if (!motors || !design.Problems().empty() || !MotorProblem(design).isEmpty()) {
        return {};
    }
    const auto flight = rocketry::EstimateVerticalFlight(design, *motors, setup_.Conditions());
    const auto checks = rocketry::CheckFins(design, *motors, flight, setup_.Conditions());
    const double air = rocketry::StandardAir(setup_.siteHeight).density;

    // The checks list the fins of the rocket and then those of each side group, in history order.
    std::vector<std::vector<const document::FeatureNode*>> features(design.sides.size() + 1);
    const auto all = session_.ListFeatures();
    for (const auto& feature : all) {
        const auto part = std::ranges::find(rocket.featureIds, feature.id);
        if (part != rocket.featureIds.end() && feature.type == document::FeatureType::RocketFins) {
            features[static_cast<std::size_t>(rocket.featureSides[static_cast<std::size_t>(part - rocket.featureIds.begin())] + 1)]
                .push_back(&feature);
        }
    }
    std::vector<FinLoad> loads;
    QStringList names;
    std::size_t next = 0;
    for (std::size_t group = 0; group < features.size(); ++group) {
        const auto* side = group == 0 ? nullptr : &design.sides[group - 1];
        const auto& own = side ? side->design : design;
        for (std::size_t i = 0; i < own.fins.size() && i < features[group].size() && next < checks.size(); ++i, ++next) {
            const auto& feature = *features[group][i];
            FinLoad load;
            load.name = checks[next].name;
            load.bodyId = feature.outputBodyId;
            load.axis = rocket.tip;
            if (side) { // The first of them
                load.axis.x += 1000.0 * side->distance * std::cos(side->turn);
                load.axis.y += 1000.0 * side->distance * std::sin(side->turn);
            }
            const auto material = feature.parameters.find(document::param::kMaterial);
            load.material = rocketry::LibraryName(material == feature.parameters.end() ? rocketry::kBalsa : static_cast<int>(material->second));
            load.force = rocketry::FinSideForce(own.fins[i], own.MaxRadius(), checks[next].highestPressure, flight.maxMach,
                                                kFinLoadAngle * std::numbers::pi / 180.0);
            load.speed = std::sqrt(2.0 * checks[next].highestPressure / air);
            loads.push_back(std::move(load));
            names << QString::fromStdString(checks[next].name);
        }
    }
    if (loads.size() < 2) {
        return loads.empty() ? std::nullopt : std::optional(loads.front());
    }
    for (qsizetype i = 0; i < names.size(); ++i) { // So that equal names can be told apart
        names[i] = tr("%1: %2").arg(i + 1).arg(names[i]);
    }
    bool chosen = false;
    const QString name = QInputDialog::getItem(this, tr("Check Fin Strength"), tr("Fins:"), names, 0, false, &chosen);
    return chosen ? std::optional(loads[static_cast<std::size_t>(std::max<qsizetype>(0, names.indexOf(name)))]) : std::nullopt;
}

std::vector<std::string> RocketPanel::Bodies(std::optional<int> stage) const {
    return BodiesOf([&](std::size_t i) {
        return !stage || rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].featureStages[i] == *stage;
    });
}

std::vector<std::string> RocketPanel::SideBodies(int side) const {
    return BodiesOf([&](std::size_t i) {
        return rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].featureSides[i] == side;
    });
}

std::vector<std::string> RocketPanel::BodiesOf(const std::function<bool(std::size_t)>& wanted) const {
    std::vector<std::string> bodies;
    if (rockets_.empty()) {
        return bodies;
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const auto& parts = rocket.featureIds;
    for (const auto& feature : session_.ListFeatures()) {
        const auto part = std::ranges::find(parts, feature.id);
        if (feature.outputBodyId.empty() || part == parts.end() ||
            !wanted(static_cast<std::size_t>(part - parts.begin()))) {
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
    if (rockets_.empty()) {
        return {};
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    const auto motors = setup_.Plan(rocket.design);
    if (!motors) {
        return {};
    }
    const double balance = rocketry::StagedRocket(rocket.design, *motors).CenterOfGravity(0.0);
    return {rocket.tip.x, rocket.tip.y, rocket.tip.z - 1000.0 * balance};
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
    if (std::string_view(name) == "rocketStages") {
        value->setWordWrap(true);
        stagesLabel_ = text;
    }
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
    show(delay_, setup_.ejectionDelay ? std::max(*setup_.ejectionDelay, delay_->singleStep() / 10.0) : delay_->minimum());
    const int stages = StageCount();
    {
        const QSignalBlocker quiet(stageChoice_);
        const int chosen = std::clamp(stageChoice_->currentIndex(), 0, stages + SideCount() - 1);
        stageChoice_->clear();
        for (int i = 0; i < stages; ++i) {
            stageChoice_->addItem(stages > 1 || i > 0 ? StageName(i) : tr("Rocket"));
        }
        for (int i = 0; i < SideCount(); ++i) {
            stageChoice_->addItem(SideName(i));
        }
        stageChoice_->setCurrentIndex(chosen);
    }
    stageChoice_->setVisible(stages + SideCount() > 1);
    staging_->setVisible(Stage() > 0);
    if (Stage() > 0) {
        const auto& stage = StageOf(setup_);
        show(drop_, stage.dropDelay);
        show(light_, stage.lightDelay);
        const bool drops = Side() < 0 || Design()->sides[static_cast<std::size_t>(Side())].dropsOff;
        qobject_cast<QFormLayout*>(staging_->layout())->setRowVisible(drop_, drops);
        lightLabel_->setText(Side() < 0 ? tr("Next stage lights after:") : tr("Lights after the stage:"));
        light_->setToolTip(Side() < 0 ? tr("Seconds from the drop until the next motor lights")
                                      : tr("Seconds from the moment when the stage that carries them lights"));
    }
    const Motor* chosenMotor = Side() < 0 ? setup_.MotorOf(Stage()) : setup_.SideMotor(Side());
    removeMotor_->setVisible(chosenMotor != nullptr);
    if (!chosenMotor) {
        motorName_->setText(tr("No motor chosen"));
        return;
    }
    const Motor& motor = *chosenMotor;
    const int count = MountHere().count;
    const QString several = count > 1    ? tr("%1 motors side by side: ").arg(count)
                            : Side() < 0 ? tr("Motor: ")
                                         : tr("Motor of each: ");
    motorName_->setText(several + tr("%1 (%2)\nClass %3, %4 Ns, %5 s, %6 × %7 mm")
                            .arg(QString::fromStdString(motor.name), QString::fromStdString(motor.manufacturer),
                                 MotorClass(motor), Fixed(motor.TotalImpulse(), 1),
                                 Fixed(motor.BurnTime(), 1), Fixed(1000.0 * motor.diameter, 0),
                                 Fixed(1000.0 * motor.length, 0)));
}

void RocketPanel::ChooseMotor() {
    const double room = MountHere().diameter;
    const double largest = room > 0.0 ? room + kMotorPlay : 0.0;
    if (const Motor* motor = ChooseReadyMotor(this, largest)) {
        TakeMotor(*motor);
    }
}

void RocketPanel::LookUpMotorOnline() {
#ifdef SPARK3D_HAS_MOTOR_LOOKUP
    const double room = MountHere().diameter;
    // Tests set the address of their own server.
    if (auto motor = LookUpMotor(this, room > 0.0 ? room + kMotorPlay : 0.0, property("motorLookupAddress").toUrl())) {
        TakeMotor(std::move(motor));
    }
#endif
}

void RocketPanel::TakeMotor(std::optional<Motor> motor) {
    ChangeSetup([&](rocketry::FlightSetup& s) {
        (Stage() == 0 ? s.motor : StageOf(s).motor) = std::move(motor);
    });
}

int RocketPanel::Stage() const {
    return std::clamp(stageChoice_->currentIndex(), 0, StageCount() + SideCount() - 1);
}

const rocketry::RocketDesign* RocketPanel::Design() const {
    return rockets_.empty() ? nullptr : &rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].design;
}

int RocketPanel::StageCount() const {
    return Design() ? Design()->StageCount() : 1;
}

int RocketPanel::SideCount() const {
    return Design() ? static_cast<int>(Design()->sides.size()) : 0;
}

rocketry::MotorMount RocketPanel::MountHere() const {
    if (!Design()) {
        return {};
    }
    return Side() < 0 ? Design()->MountOf(Stage()) : Design()->sides[static_cast<std::size_t>(Side())].design.MountOf(0);
}

rocketry::FlightSetup::Stage& RocketPanel::StageOf(rocketry::FlightSetup& setup) const {
    return Side() < 0 ? setup.BoosterOf(Stage()) : setup.SideOf(Side());
}

QString RocketPanel::SideName(int side) const {
    const auto& group = Design()->sides[static_cast<std::size_t>(side)];
    return tr("%1 (%2)").arg(QString::fromStdString(group.name)).arg(group.count);
}

QString RocketPanel::StageName(int stage) const {
    if (stage == 0) {
        return tr("Top stage");
    }
    return stage == StageCount() - 1 ? tr("Bottom stage") : tr("Stage %1 from the top").arg(stage + 1);
}

QString RocketPanel::MotorProblem(const rocketry::RocketDesign& design) const {
    const int stages = design.StageCount();
    const int sides = static_cast<int>(design.sides.size());
    const bool several = stages + sides > 1;
    for (int i = 0; i < stages + sides; ++i) {
        const bool isSide = i >= stages;
        const Motor* motor = isSide ? setup_.SideMotor(i - stages) : setup_.MotorOf(i);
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
                          .arg(LengthOf(motor->diameter, 1), LengthOf(room, 1));
        }
        if (!problem.isEmpty()) {
            const QString name = isSide ? SideName(i - stages) : stages > 1 ? StageName(i) : tr("Rocket");
            return several ? name + QStringLiteral(": ") + problem : problem;
        }
    }
    return {};
}

void RocketPanel::AskForMotorFile() {
    const QString file = files::OpenFileName(this, tr("Read Motor File"), QString(),
                                             tr("Motor Files (*.eng *.rse)"));
    if (!file.isEmpty()) {
        ReadMotorFile(file);
    }
}

void RocketPanel::ReadMotorFile(const QString& file) {
    const QString name = NameWithEnding(file);
    picked::File input(file);
    if (!input.open(QIODevice::ReadOnly) || input.size() > kLargestMotorFile) {
        QMessageBox::warning(this, tr("Read Motor File"), tr("%1 can't be read.").arg(name));
        return;
    }
    const std::string text = input.readAll().toStdString();
    const bool isRockSim = QFileInfo(name).suffix().compare(QStringLiteral("rse"), Qt::CaseInsensitive) == 0;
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
    TakeMotor(std::move(found.motors[index]));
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
    ShowSetup(); // The stages may have changed.
    fly_->setEnabled(false);
    map_->setEnabled(false);
    strength_->setEnabled(false);
    airflow_->setEnabled(StudyWind().has_value());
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

QString RocketPanel::LengthOf(double meters, int decimals) const {
    return viewport::LengthText(1000.0 * meters, document::UnitOf(session_), decimals);
}

void RocketPanel::ShowRocket(const document::Rocket& rocket) {
    for (const auto& [name, label] : values_) {
        label->setText(QStringLiteral("-"));
    }
    const auto& design = rocket.design;
    SetValue("rocketLength", LengthOf(design.BodyLength(), 0));
    SetValue("rocketDiameter", LengthOf(2.0 * design.MaxRadius(), 1));
    if (const auto problems = design.Problems(); !problems.empty()) {
        QStringList lines;
        for (const auto& problem : problems) {
            lines << QString::fromStdString(problem);
        }
        notes_->setText(lines.join(QLatin1Char('\n')));
        return;
    }

    QStringList notes;
    const QString motorProblem = MotorProblem(design);
    const bool canFly = motorProblem.isEmpty();
    const auto motors = canFly ? setup_.Plan(design) : std::nullopt;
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
        notes << motorProblem;
    }

    const rocketry::RocketAerodynamics air(design);
    const double margin = rocketry::StabilityMargin(air, balance);
    SetValue("rocketMass", tr("%1 g").arg(Fixed(1000.0 * weight, 1)));
    SetValue("rocketBalance", LengthOf(balance, 0));
    SetValue("rocketPressure", LengthOf(air.Normal(0.3).centerOfPressure, 0));
    SetValue("rocketStability", tr("%1 diameters").arg(Fixed(margin, 2)));
    if (margin < 0.0) {
        notes << tr("The rocket is unstable and would tumble. Use larger fins, move them back, or add weight to the nose.");
    } else if (margin < kSafeMargin) {
        notes << tr("The stability is below 1 diameter. Use larger fins or add weight to the nose.");
    } else if (canFly && margin > kLargeMargin) { // The motor still moves the balance point back.
        notes << tr("The stability is above 3 diameters, so the rocket turns into the wind.");
    }

    for (int i = 0; i < static_cast<int>(design.sides.size()); ++i) {
        if (canFly && design.sides[static_cast<std::size_t>(i)].dropsOff && !setup_.SideMotor(i)) {
            notes << tr("%1 have no motor, so they stay on the rocket. Choose them in the list above to give them one.").arg(SideName(i));
        }
    }
    const bool drops = design.StageCount() > 1 ||
                       std::ranges::any_of(design.sides, [](const auto& side) { return side.dropsOff; });
    values_.at("rocketStages")->setVisible(drops);
    stagesLabel_->setVisible(drops);
    auto fins = rocketry::CheckFins(design, setup_.Conditions());
    auto tubes = rocketry::CheckTubes(design);
    if (motors) {
        const Motor& motor = motors->top;
        const auto flight = rocketry::EstimateVerticalFlight(design, *motors, setup_.Conditions());
        if (!flight.liftsOff) {
            notes << tr("The motor is too weak to lift the rocket.");
        } else {
            fly_->setEnabled(true);
            map_->setEnabled(true);
            strength_->setEnabled(!fins.empty());
            QStringList stages;
            for (int i = 0; i < static_cast<int>(flight.sides.size()); ++i) {
                const auto& side = flight.sides[static_cast<std::size_t>(i)];
                if (side.dropHeight <= 0.0 || !design.sides[static_cast<std::size_t>(i)].dropsOff || !setup_.SideMotor(i)) {
                    continue;
                }
                stages << tr("%1 drop off after %2 s at %3 m, then the stability is %4 diameters")
                              .arg(SideName(i), Fixed(side.times.drop, 1), Fixed(side.dropHeight, 0), Fixed(side.margin, 2));
                if (side.margin < kSafeMargin) {
                    notes << tr("After %1 have dropped off, the stability is below 1 diameter. Use larger fins on the rocket itself.")
                                 .arg(SideName(i));
                }
            }
            for (int i = design.StageCount() - 1; i > 0; --i) {
                const auto& stage = flight.stages[static_cast<std::size_t>(i)];
                const double left = flight.stages[static_cast<std::size_t>(i) - 1].margin;
                stages << tr("%1 drops off after %2 s at %3 m, then the stability is %4 diameters")
                              .arg(StageName(i), Fixed(stage.times.drop, 1), Fixed(stage.dropHeight, 0), Fixed(left, 2));
                if (left < kSafeMargin) {
                    notes << tr("After %1 has dropped off, the stability is below 1 diameter. Use larger fins on the stage in front.")
                                 .arg(StageName(i).toLower());
                }
            }
            SetValue("rocketStages", stages.join(QLatin1Char('\n')));
            if (flight.turnsTooEarly) {
                notes << tr("The rocket stops rising before its last stage lights, so it would fly to the ground. Use shorter delays.");
            }
            SetValue("rocketHeight", tr("%1 m").arg(Fixed(flight.apogee, 0)));
            SetValue("rocketSpeed", tr("%1 m/s (Mach %2)").arg(Fixed(flight.maxSpeed, 0), Fixed(flight.maxMach, 2)));
            SetValue("rocketRailExit", tr("%1 m/s").arg(Fixed(flight.railExitSpeed, 1)));
            fins = rocketry::CheckFins(design, *motors, flight, setup_.Conditions());
            tubes = rocketry::CheckTubes(design, *motors, flight, setup_.Conditions());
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
        SetValue("rocketFlutter", fins.size() > 1 ? tr("%1 m/s (%2)").arg(Fixed(*weakest->flutterSpeed, 0), QString::fromStdString(weakest->name))
                                                  : tr("%1 m/s").arg(Fixed(*weakest->flutterSpeed, 0)));
    }
    if (isAnyUnknown) {
        notes << tr("The flutter speed of some fins is not known, because the stiffness of their material is not known.");
    }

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

    // All canopies open at once act like one with the sum of their areas.
    if (const double dragArea = rocket.ParachuteDragArea(); dragArea > 0.0) {
        const double density = rocketry::StandardAir(setup_.siteHeight).density;
        const double speed = rocketry::DescentSpeed(landingWeight, std::sqrt(4.0 * dragArea / std::numbers::pi), 1.0, density);
        SetValue("rocketDescent", tr("%1 m/s").arg(Fixed(speed, 1)));
        if (speed > kFastLanding) {
            notes << tr("It lands faster than %1 m/s and may break. Use a larger parachute.").arg(kFastLanding);
        }
    } else {
        notes << (design.StageCount() > 1 ? tr("There is no parachute in the top stage yet.") : tr("There is no parachute yet."));
    }
    notes_->setText(notes.join(QStringLiteral("\n\n")));
}

} // namespace spark3d::ui::desktop
