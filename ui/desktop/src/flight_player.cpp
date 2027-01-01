#include "flight_player.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/aircraft/attitude.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using flight::FlightSample;
using kernel::Vec3;

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kMm = 1000.0;
constexpr int kFrameMs = 30;
constexpr int kStepsPerSecond = 50; // Of the slider
constexpr double kRates[] = {0.25, 0.5, 1.0, 2.0, 5.0, 10.0};

enum View { Follow, WholePath };
enum Graph { Height, Speed, Attitude, Motors, Voltage, Current };

Vec3 Millimeters(const Vec3& meters) {
    return {kMm * meters.x, kMm * meters.y, kMm * meters.z};
}

void Shift(viewport::CameraState& camera, const Vec3& by) {
    for (auto* point : {&camera.position, &camera.focalPoint}) {
        (*point)[0] += by.x;
        (*point)[1] += by.y;
        (*point)[2] += by.z;
    }
}

/// A round distance of at least this.
double RoundUp(double value) {
    const double power = std::pow(10.0, std::floor(std::log10(value)));
    for (const double digit : {1.0, 2.0, 5.0}) {
        if (digit * power >= value) {
            return digit * power;
        }
    }
    return 10.0 * power;
}

} // namespace

FlightPlayer::FlightPlayer(QWidget* parent) : QWidget(parent) {
    play_ = new QToolButton(this);
    play_->setObjectName(QStringLiteral("playFlight"));
    play_->setCheckable(true);
    play_->setMinimumWidth(64);
    place_ = new QSlider(Qt::Horizontal, this);
    place_->setObjectName(QStringLiteral("flightTime"));
    rate_ = new QComboBox(this);
    rate_->setObjectName(QStringLiteral("flightRate"));
    for (const double rate : kRates) {
        rate_->addItem(QLocale().toString(rate) + QStringLiteral("×"), rate);
    }
    rate_->setCurrentIndex(2);
    rate_->setToolTip(tr("How fast the flight is played"));
    view_ = new QComboBox(this);
    view_->setObjectName(QStringLiteral("flightView"));
    view_->addItems({tr("Follow the aircraft"), tr("Show the whole path")});
    auto* close = new QToolButton(this);
    close->setObjectName(QStringLiteral("closeFlight"));
    close->setText(tr("End Flight"));
    choice_ = new QComboBox(this);
    choice_->setObjectName(QStringLiteral("flightGraphChoice"));
    text_ = new QLabel(this);
    text_->setObjectName(QStringLiteral("flightValues"));
    text_->setMinimumWidth(190);
    graph_ = new CircuitGraph(this);
    graph_->setObjectName(QStringLiteral("flightGraph"));
    graph_->setMinimumHeight(130);

    auto* controls = new QHBoxLayout;
    controls->addWidget(play_);
    controls->addWidget(place_, 1);
    controls->addWidget(rate_);
    controls->addWidget(view_);
    controls->addWidget(close);
    auto* side = new QVBoxLayout;
    side->addWidget(choice_);
    side->addWidget(text_);
    side->addStretch();
    auto* lower = new QHBoxLayout;
    lower->addLayout(side);
    lower->addWidget(graph_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 4, 8, 4);
    layout->addLayout(controls);
    layout->addLayout(lower, 1);

    timer_.setInterval(kFrameMs);
    connect(&timer_, &QTimer::timeout, this, &FlightPlayer::Tick);
    connect(play_, &QToolButton::clicked, this, &FlightPlayer::SetPlaying);
    connect(place_, &QSlider::valueChanged, this, [this](int value) { GoTo(static_cast<double>(value) / kStepsPerSecond); });
    connect(view_, &QComboBox::currentIndexChanged, this, &FlightPlayer::ChangeView);
    connect(choice_, &QComboBox::currentIndexChanged, this, &FlightPlayer::ShowGraph);
    connect(close, &QToolButton::clicked, this, &FlightPlayer::CloseRequested);
}

void FlightPlayer::Play(viewport::ViewportWidget* view, std::vector<std::string> bodies, const Vec3& center,
                        aircraft::PlannedFlight flight, const flight::Quaternion& toFlight,
                        std::vector<Drop> drops) {
    Stop();
    drops_ = std::move(drops);
    toFlight_ = toFlight;
    viewport_ = view;
    bodies_ = std::move(bodies);
    center_ = center;
    flight_ = std::move(flight);
    viewport_->FinishTurn();
    before_ = viewport_->CaptureCameraState();
    hiddenBefore_ = viewport_->HiddenBodies();
    cameraAt_ = center_;
    shown_ = true;
    FillValues();
    {
        const QSignalBlocker quiet(choice_);
        choice_->clear();
        choice_->addItem(tr("Height"), Height);
        choice_->addItem(tr("Speed"), Speed);
        choice_->addItem(tr("Pitch and bank"), Attitude);
        if (!values_.motors.empty()) {
            choice_->addItem(tr("Motor speeds"), Motors);
            choice_->addItem(tr("Battery voltage"), Voltage);
            choice_->addItem(tr("Battery current"), Current);
        }
    }
    ShowGraph();
    ShowPath();
    {
        const QSignalBlocker quiet(place_);
        place_->setRange(0, static_cast<int>(std::ceil(flight_.record.back().time * kStepsPerSecond)));
        place_->setValue(0);
        const QSignalBlocker still(view_);
        view_->setCurrentIndex(Follow);
    }
    GoTo(0.0);
    SetPlaying(true);
}

void FlightPlayer::Stop() {
    if (!shown_) {
        return;
    }
    shown_ = false;
    SetPlaying(false);
    graph_->Show(nullptr, {});
    if (viewport_) {
        viewport_->SetBodyShifts({});
        viewport_->SetHiddenBodies(hiddenBefore_);
        viewport_->ClearResult();
        viewport_->ShowSymbols({}, 1.0);
        viewport_->RestoreCameraState(before_);
    }
}

void FlightPlayer::FillValues() {
    values_ = {};
    const double speed = units_.MetersPerSecondInSpeed();
    for (const FlightSample& at : flight_.record) {
        const auto attitude = aircraft::AttitudeOf(at);
        values_.time.push_back(at.time);
        values_.height.push_back(at.heightAboveGround / units_.MetersInHeight());
        values_.groundSpeed.push_back(std::hypot(at.velocity.x, at.velocity.y, at.velocity.z) / speed);
        values_.airspeed.push_back(at.airspeed / speed);
        values_.climb.push_back(at.velocity.z / speed);
        values_.pitch.push_back(attitude.pitch * kDegrees);
        values_.bank.push_back(attitude.bank * kDegrees);
        values_.angleOfAttack.push_back(at.angleOfAttack * kDegrees);
    }
    if (flight_.drive.empty()) {
        return;
    }
    values_.motors.resize(flight_.drive.front().turnsPerMinute.size());
    for (std::size_t i = 0; i < flight_.record.size(); ++i) {
        const auto& drive = flight_.drive[std::min(i, flight_.drive.size() - 1)];
        values_.voltage.push_back(drive.batteryVoltage);
        values_.current.push_back(drive.batteryCurrentA);
        for (std::size_t m = 0; m < values_.motors.size(); ++m) {
            values_.motors[m].push_back(drive.turnsPerMinute[m]);
        }
    }
}

void FlightPlayer::ShowGraph() {
    if (!shown_) {
        return;
    }
    CircuitGraph::Axes axes{tr("Time in s"), QStringLiteral("s"), {}, {}, {}, true, 1};
    std::vector<CircuitGraph::Line> lines;
    const auto add = [&lines](const QString& name, const std::vector<double>& values) {
        lines.push_back({name, CircuitGraph::LineColor(static_cast<int>(lines.size())), &values});
    };
    const auto scale = [&axes](const QString& up, const QString& unit) {
        axes.up = up;
        axes.upUnit = unit;
    };
    switch (choice_->currentData().toInt()) {
    case Speed:
        scale(tr("Speed in %1").arg(units_.SpeedSymbol()), units_.SpeedSymbol());
        add(tr("Through the air"), values_.airspeed);
        add(tr("Over the ground"), values_.groundSpeed);
        add(tr("Upwards"), values_.climb);
        break;
    case Attitude:
        scale(tr("Angle in degrees"), QStringLiteral("°"));
        add(tr("Pitch"), values_.pitch);
        add(tr("Bank"), values_.bank);
        if (values_.motors.empty()) {
            add(tr("Angle of attack"), values_.angleOfAttack);
        }
        break;
    case Motors:
        scale(tr("Turns per minute"), QStringLiteral("rpm"));
        axes.fromZero = false;
        axes.decimals = 0;
        for (std::size_t m = 0; m < values_.motors.size(); ++m) {
            add(tr("Motor %1").arg(m + 1), values_.motors[m]);
        }
        break;
    case Voltage:
        scale(tr("Voltage in V"), QStringLiteral("V"));
        axes.fromZero = false;
        axes.decimals = 2;
        add(tr("Battery"), values_.voltage);
        break;
    case Current:
        scale(tr("Current in A"), QStringLiteral("A"));
        add(tr("Battery"), values_.current);
        break;
    default:
        scale(tr("Height in %1").arg(units_.HeightSymbol()), units_.HeightSymbol());
        axes.fromZero = !values_.motors.empty(); // An airplane starts high up.
        add(tr("Height"), values_.height);
        break;
    }
    graph_->SetAxes(std::move(axes));
    graph_->Show(&values_.time, std::move(lines));
}

void FlightPlayer::ShowPath() {
    const auto& record = flight_.record;
    viewport::ResultSurface path;
    path.keepBody = true;
    path.title = tr("Speed (%1)").arg(units_.SpeedSymbol()).toStdString();
    path.high = std::max(1.0, *std::ranges::max_element(values_.airspeed));
    path.low = std::min(*std::ranges::min_element(values_.airspeed), path.high - 1.0);
    Vec3 low = record.front().position;
    Vec3 high = low;
    viewport::ResultSurface::Line line;
    constexpr std::size_t kSkip = 5; // Of 50 samples each second
    for (std::size_t i = 0; i < record.size(); i += i + 1 == record.size() ? 1 : std::min(kSkip, record.size() - 1 - i)) {
        const Vec3& p = record[i].position;
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        line.points.push_back(Millimeters(p));
        line.values.push_back(values_.airspeed[i]);
    }
    // Lines down to the ground show the height.
    const std::size_t apart = std::max<std::size_t>(1, line.points.size() / 40);
    for (std::size_t i = 0; i < line.points.size(); i += apart) {
        const Vec3& p = line.points[i];
        path.plainLines.push_back({p, {p.x, p.y, 0.0}});
    }
    path.lines.push_back(std::move(line));

    const double across = std::max({high.x - low.x, high.y - low.y, 0.5 * high.z, 4.0});
    const double step = RoundUp(across / 8.0);
    const auto from = [&](double v) { return step * (std::floor(v / step) - 1.0); };
    const auto to = [&](double v) { return step * (std::ceil(v / step) + 1.0); };
    for (double x = from(low.x); x <= to(high.x) + 0.1 * step; x += step) {
        path.plainLines.push_back({Millimeters({x, from(low.y), 0.0}), Millimeters({x, to(high.y), 0.0})});
    }
    for (double y = from(low.y); y <= to(high.y) + 0.1 * step; y += step) {
        path.plainLines.push_back({Millimeters({from(low.x), y, 0.0}), Millimeters({to(high.x), y, 0.0})});
    }
    markSize_ = kMm * 0.03 * std::max(across, high.z);
    viewport_->ShowResult(path);
}

void FlightPlayer::SetPlaying(bool playing) {
    if (playing && time_ >= flight_.record.back().time) {
        GoTo(0.0);
    }
    play_->setChecked(playing);
    play_->setText(playing ? tr("Pause") : tr("Play"));
    if (playing) {
        clock_.start();
        timer_.start();
    } else {
        timer_.stop();
    }
}

void FlightPlayer::Tick() {
    const double end = flight_.record.back().time;
    GoTo(std::min(end, time_ + 1.0e-3 * static_cast<double>(clock_.restart()) * rate_->currentData().toDouble()));
    if (time_ >= end) {
        SetPlaying(false);
    }
}

void FlightPlayer::GoTo(double seconds) {
    if (!shown_ || !viewport_) {
        return;
    }
    time_ = seconds;
    const FlightSample at = flight::SampleAt(flight_.record, seconds);
    const Vec3 place = Millimeters(at.position);
    const auto turn = [&](const Vec3& v) { return flight::Rotate(at.attitude, flight::Rotate(toFlight_, v)); };
    const Vec3 arm = turn(center_);
    const kernel::Plane3 motion{{place.x - arm.x, place.y - arm.y, place.z - arm.z},
                                turn({0.0, 0.0, 1.0}), turn({1.0, 0.0, 0.0})};
    std::vector<viewport::BodyShift> shifts;
    for (const auto& body : bodies_) {
        shifts.push_back({body, motion});
    }
    auto gone = hiddenBefore_;
    for (const auto& drop : drops_) {
        if (seconds >= drop.time) {
            gone.insert(gone.end(), drop.bodies.begin(), drop.bodies.end());
        }
    }
    viewport_->SetHiddenBodies(gone);
    if (view_->currentIndex() == Follow) {
        auto camera = viewport_->CaptureCameraState();
        Shift(camera, {place.x - cameraAt_.x, place.y - cameraAt_.y, place.z - cameraAt_.z});
        viewport_->SetBodyShifts(shifts);
        viewport_->RestoreCameraState(camera);
    } else {
        viewport_->SetBodyShifts(shifts);
        viewport::StudySymbol dot;
        dot.shape = viewport::StudySymbol::Shape::Dot;
        dot.at = place;
        dot.along = {0.0, 0.0, 1.0};
        dot.color = {0xe0, 0x7a, 0x10};
        viewport_->ShowSymbols({dot}, markSize_);
    }
    cameraAt_ = place;

    {
        const QSignalBlocker quiet(place_);
        place_->setValue(static_cast<int>(std::lround(seconds * kStepsPerSecond)));
    }
    graph_->SetMarker(seconds);
    const auto index = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(
        std::ranges::upper_bound(values_.time, seconds) - values_.time.begin() - 1, 0, static_cast<std::ptrdiff_t>(values_.time.size()) - 1));
    const QLocale locale;
    const auto number = [&locale](double value, int decimals = 1) { return locale.toString(value, 'f', decimals); };
    QString text = tr("Time: %1 of %2 s\nHeight: %3\nSpeed: %4\nBank: %5°  Pitch: %6°")
                       .arg(number(seconds), number(values_.time.back()), number(values_.height[index]) + QLatin1Char(' ') + units_.HeightSymbol(),
                            number(values_.airspeed[index]) + QLatin1Char(' ') + units_.SpeedSymbol(),
                            number(values_.bank[index], 0), number(values_.pitch[index], 0));
    if (!flight_.drive.empty()) {
        text += tr("\nBattery: %1 V, %2 A\nUsed: %3 mAh")
                    .arg(number(values_.voltage[index]), number(values_.current[index]),
                         number(flight_.drive[std::min(index, flight_.drive.size() - 1)].usedMah, 0));
    }
    text_->setText(text);
}

void FlightPlayer::ChangeView() {
    if (!shown_ || !viewport_) {
        return;
    }
    if (view_->currentIndex() == Follow) {
        viewport_->ShowSymbols({}, 1.0);
        auto camera = before_;
        Shift(camera, {cameraAt_.x - center_.x, cameraAt_.y - center_.y, cameraAt_.z - center_.z});
        viewport_->RestoreCameraState(camera);
    } else {
        Vec3 low = flight_.record.front().position;
        Vec3 high = low;
        for (const auto& at : flight_.record) {
            const Vec3& p = at.position;
            low = {std::min(low.x, p.x), std::min(low.y, p.y), 0.0};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        const double radius = kMm * std::max(2.0, 0.6 * std::hypot(high.x - low.x, high.y - low.y, high.z));
        auto camera = before_;
        const std::array<double, 3> middle{0.5 * kMm * (low.x + high.x), 0.5 * kMm * (low.y + high.y), 0.5 * kMm * high.z};
        std::array<double, 3> way{};
        double length = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            way[i] = camera.position[i] - camera.focalPoint[i];
            length = std::hypot(length, way[i]);
        }
        const double away = radius / std::sin(0.5 * std::clamp(camera.viewAngle, 5.0, 120.0) / kDegrees);
        for (std::size_t i = 0; i < 3; ++i) {
            camera.focalPoint[i] = middle[i];
            camera.position[i] = middle[i] + away * (length > 0.0 ? way[i] / length : (i == 2 ? 1.0 : 0.0));
        }
        camera.parallelScale = radius;
        viewport_->RestoreCameraState(camera);
    }
    GoTo(time_);
}

} // namespace spark3d::ui::desktop
