#include "rocket_panel.hpp"

#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "rocket_lists.hpp"
#include "rocket_results.hpp"
#include "rocket_texts.hpp"
#ifdef SPARK3D_HAS_MOTOR_LOOKUP
#include "motor_lookup.hpp"
#endif
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
#include "landing_map.hpp"
#endif
#include "spark3d/document/command_session.hpp"
#include "spark3d/rocketry/staging.hpp"
#include "spark3d/ui/files/picked_address.hpp"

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
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using rocketry::Motor;

namespace {

/// The limits of the fields, in meters and meters per second
constexpr double kShortestRail = 0.1;
constexpr double kLongestRail = 100.0;
constexpr double kLowestSite = -400.0;
constexpr double kHighestSite = 6000.0;
constexpr double kStrongestWind = 40.0;

/// Motors come from any program, so a file can hold far more than a motor. Nobody needs that much.
constexpr qint64 kLargestMotorFile = 20 * 1024 * 1024;

} // namespace

void RocketPanel::AddMotorChoice(QWidget* content, QVBoxLayout* column) {
    motorName_ = new QLabel(content);
    motorName_->setObjectName(QStringLiteral("rocketMotor"));
    motorName_->setWordWrap(true);
    column->addWidget(motorName_);
    auto* buttons = new QHBoxLayout;
    auto* choose = new QPushButton(tr("Choose..."), content);
    choose->setObjectName(QStringLiteral("chooseMotorButton"));
    choose->setToolTip(tr("Takes one of the motors that come with Spark Designer"));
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
}

void RocketPanel::AddLaunch(QWidget* content, QVBoxLayout* column) {
    auto* launch = new QFormLayout;
    const auto length = [&](const char* name, const QString& label, int decimals) { // ShowSetup gives it its unit.
        auto* field = new QDoubleSpinBox(content);
        field->setObjectName(QLatin1String(name));
        field->setDecimals(decimals);
        field->setKeyboardTracking(false);
        launch->addRow(label, field);
        return field;
    };
    rail_ = length("railLength", tr("Launch rail:"), 2);
    site_ = length("siteHeight", tr("Site above sea level:"), 0);
    connect(rail_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { ChangeSetup([v, this](rocketry::FlightSetup& s) { s.railLength = v * Units().MetersInHeight(); }); });
    connect(site_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { ChangeSetup([v, this](rocketry::FlightSetup& s) { s.siteHeight = v * Units().MetersInHeight(); }); });
    column->addLayout(launch);
}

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

    AddMotorChoice(content, column);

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

    AddLaunch(content, column);

    results_ = new RocketResults(content);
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
    wind_ = new QDoubleSpinBox(box); // ShowSetup gives it its unit.
    wind_->setObjectName(QStringLiteral("windSpeed"));
    wind_->setDecimals(1);
    wind_->setToolTip(tr("The same at every height"));
    wind_->setKeyboardTracking(false);
    form->addRow(tr("Wind:"), wind_);
    connect(wind_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { ChangeSetup([v, this](Setup& s) { s.windSpeed = v * Units().MetersPerSecondInSpeed(); }); });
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
    launch.parachutes = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].TopParachutes();
    return launch;
}
#endif

void RocketPanel::ShowLandingMap() {
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    if (!map_->isEnabled()) {
        return;
    }
    const auto& rocket = rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())];
    LandingMapDialog dialog(rocket.design, *setup_.Plan(rocket.design), Launch(), Units(), this);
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
    flown_->setText(FlightLines(flight, launch, rocket.design, setup_, Units()).join(QLatin1Char('\n')));
#ifdef SPARK3D_HAS_AIRCRAFT // Which brings the player
    play_->setVisible(!inCommandPanel_ && flight.liftsOff && flight.record.size() > 1);
#endif
    emit FlightOutdated(); // The one before
    flight_ = flight;
#endif
}

std::optional<RocketWind> RocketPanel::StudyWind() const {
    if (!Design()) {
        return {};
    }
    return WindAround(rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())], session_.ListFeatures(), setup_,
                      MotorProblem(setup_, *Design(), document::UnitOf(session_)).isEmpty());
}

std::optional<FinLoad> RocketPanel::ChooseFin() {
    if (!Design() || !MotorProblem(setup_, *Design(), document::UnitOf(session_)).isEmpty()) {
        return {};
    }
    const auto loads = FinLoads(rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())], session_.ListFeatures(), setup_);
    if (loads.size() < 2) {
        return loads.empty() ? std::nullopt : std::optional(loads.front());
    }
    QStringList names;
    for (const auto& load : loads) { // With numbers, so that equal names can be told apart
        names << tr("%1: %2").arg(names.size() + 1).arg(QString::fromStdString(load.name));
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

FlightUnits RocketPanel::Units() const {
    return FlightUnits(document::UnitOf(session_));
}

void RocketPanel::ShowSetup() {
    Units().ShowHeight(rail_, kShortestRail, kLongestRail, setup_.railLength);
    Units().ShowHeight(site_, kLowestSite, kHighestSite, setup_.siteHeight);
    Units().ShowSpeed(wind_, kStrongestWind, setup_.windSpeed);
    const auto show = [](QDoubleSpinBox* field, double value) {
        const QSignalBlocker quiet(field);
        field->setValue(value);
    };
    show(windFrom_, setup_.windFrom);
    show(tilt_, setup_.railTilt);
    show(tiltTo_, setup_.railDirection);
    show(delay_, setup_.ejectionDelay ? std::max(*setup_.ejectionDelay, delay_->singleStep() / 10.0) : delay_->minimum());
    // Those with a height or a place of their own do not wait for the motor.
    const auto parachutes = Design() ? rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())].TopParachutes()
                                     : std::vector<rocketry::Parachute>();
    const bool counts = parachutes.empty() || std::ranges::any_of(parachutes, [](const auto& parachute) {
                            return parachute.opening == rocketry::ParachuteOpening::Charge;
                        });
    delay_->setEnabled(counts);
    delay_->setToolTip(counts ? tr("Seconds from burnout until the parachute opens. Type 0 to open it at the top. "
                                   "To open one at a height, double-click it in the browser")
                              : tr("Each parachute has its own setting. Double-click it in the browser to change it"));
    const int stages = StageCount();
    {
        const QSignalBlocker quiet(stageChoice_);
        const int chosen = std::clamp(stageChoice_->currentIndex(), 0, stages + SideCount() - 1);
        stageChoice_->clear();
        for (int i = 0; i < stages; ++i) {
            stageChoice_->addItem(stages > 1 || i > 0 ? StageName(*Design(), i) : tr("Rocket"));
        }
        for (int i = 0; i < SideCount(); ++i) {
            stageChoice_->addItem(SideName(*Design(), i));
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
    const auto found = results_->Show(rockets_[static_cast<std::size_t>(rocketChoice_->currentIndex())], setup_,
                                      document::UnitOf(session_));
    fly_->setEnabled(found.canFly);
    map_->setEnabled(found.canFly);
    strength_->setEnabled(found.canFly && found.hasFins);
    notes_->setText(found.notes.join(QStringLiteral("\n\n")));
}

} // namespace spark3d::ui::desktop
