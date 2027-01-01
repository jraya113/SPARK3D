#include "landing_map.hpp"

#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

const QColor kLanded(0x2f, 0x7e, 0xd8);
const QColor kHard(0xd9, 0x3a, 0x2b);

/// 1, 2 or 5 times a power of ten, so that about four rings fit.
double RingStep(double reach) {
    const double rough = std::max(reach, 1.0) / 4.0;
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    for (const double factor : {1.0, 2.0, 5.0}) {
        if (factor * power >= rough) {
            return factor * power;
        }
    }
    return 10.0 * power;
}

} // namespace

void LandingMap::Show(rocketry::LandingSpread spread, const FlightUnits& units) {
    units_ = units;
    spread_ = std::move(spread);
    update();
}

void LandingMap::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().base());
    const QColor text = palette().color(QPalette::Text);
    painter.setPen(text);
    if (spread_.points.empty()) {
        painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Click Calculate to fly the rocket many times."));
        return;
    }
    // The pad and every landing, with the same scale both ways.
    double west = 0.0;
    double east = 0.0;
    double south = 0.0;
    double north = 0.0;
    for (const auto& p : spread_.points) {
        west = std::min(west, p.east);
        east = std::max(east, p.east);
        south = std::min(south, p.north);
        north = std::max(north, p.north);
    }
    const int line = fontMetrics().height();
    const QRectF area = QRectF(rect()).adjusted(line, 2.0 * line, -line, -line);
    const double scale = std::min(area.width() / std::max(10.0, east - west), area.height() / std::max(10.0, north - south));
    const QPointF pad(area.center().x() - scale * (west + east) / 2.0, area.center().y() + scale * (south + north) / 2.0);

    double reach = 0.0; // To the farthest corner of the picture
    for (const QPointF corner : {rect().topLeft(), rect().topRight(), rect().bottomLeft(), rect().bottomRight()}) {
        reach = std::max(reach, std::hypot(corner.x() - pad.x(), corner.y() - pad.y()) / scale);
    }
    QColor faint = text;
    faint.setAlphaF(0.25F);
    const double step = units_.MetersInHeight() * RingStep(std::max({east - west, north - south, 10.0}) / units_.MetersInHeight());
    painter.setBrush(Qt::NoBrush);
    for (double ring = step; ring < reach; ring += step) {
        painter.setPen(faint);
        painter.drawEllipse(pad, ring * scale, ring * scale);
        painter.setPen(text);
        const QString label = units_.Height(ring);
        // Beside the ring, on the side of the pad where more of it is in sight.
        const double side = pad.x() < rect().center().x() ? 1.0 : -1.0;
        const double width = fontMetrics().horizontalAdvance(label);
        painter.drawText(QPointF(pad.x() + side * ring * scale - (side > 0.0 ? width + 3.0 : -3.0), pad.y() - 3.0), label);
    }

    painter.setPen(Qt::NoPen);
    for (const auto& p : spread_.points) {
        QColor color = p.hasOpened ? kLanded : kHard;
        color.setAlphaF(0.7F);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(pad.x() + scale * p.east, pad.y() - scale * p.north), 3.5, 3.5);
    }
    painter.setPen(QPen(text, 2.0));
    painter.drawLine(QPointF(pad.x() - 6.0, pad.y()), QPointF(pad.x() + 6.0, pad.y()));
    painter.drawLine(QPointF(pad.x(), pad.y() - 6.0), QPointF(pad.x(), pad.y() + 6.0));
    painter.drawText(QPointF(pad.x() + 8.0, pad.y() + line), tr("Pad"));
    // North, in the corner
    const QPointF tip(rect().right() - 1.5 * line, 0.5 * line);
    painter.drawLine(tip, tip + QPointF(0.0, 1.6 * line));
    painter.drawLine(tip, tip + QPointF(-4.0, 6.0));
    painter.drawLine(tip, tip + QPointF(4.0, 6.0));
    painter.drawText(tip + QPointF(-fontMetrics().horizontalAdvance(tr("N")) - 6.0, 1.2 * line), tr("N"));
}

LandingMapDialog::LandingMapDialog(rocketry::RocketDesign design, rocketry::MotorPlan motors, rocketry::RocketLaunch launch,
                                   const FlightUnits& units, QWidget* parent)
    : QDialog(parent), design_(std::move(design)), motors_(std::move(motors)), launch_(std::move(launch)), units_(units) {
    setObjectName(QStringLiteral("landingMapDialog"));
    setWindowTitle(tr("Landing Map"));
    auto* outer = new QVBoxLayout(this);
    auto* row = new QHBoxLayout;
    auto* left = new QVBoxLayout;
    auto* intro = new QLabel(tr("No two launches are alike. Enter how much each value may differ. "
                                "Two of three launches stay within it."), this);
    intro->setWordWrap(true);
    left->addWidget(intro);
    auto* form = new QFormLayout;
    using Spread = rocketry::LaunchSpread;
    const auto field = [&](const char* name, const QString& label, const QString& unit, double most, double factor,
                           double Spread::*value) {
        auto* number = new QDoubleSpinBox(this);
        number->setObjectName(QLatin1String(name));
        number->setRange(0.0, most);
        number->setDecimals(1);
        number->setPrefix(tr("± "));
        number->setSuffix(unit);
        number->setValue(factor * (spread_.*value));
        form->addRow(label, number);
        connect(number, &QDoubleSpinBox::valueChanged, this, [this, value, factor](double v) { spread_.*value = v / factor; });
    };
    field("spreadWind", tr("Wind:"), QLatin1Char(' ') + units_.SpeedSymbol(), 20.0 / units_.MetersPerSecondInSpeed(),
          1.0 / units_.MetersPerSecondInSpeed(), &Spread::windSpeed);
    field("spreadWindFrom", tr("Wind direction:"), tr("°"), 60.0, 1.0, &Spread::windFrom);
    field("spreadTilt", tr("Rail tilt:"), tr("°"), 15.0, 1.0, &Spread::railTilt);
    field("spreadMotor", tr("Motor power:"), tr(" %"), 30.0, 100.0, &Spread::motorImpulse);
    field("spreadWeight", tr("Weight:"), tr(" %"), 30.0, 100.0, &Spread::weight);
    field("spreadDrag", tr("Drag:"), tr(" %"), 30.0, 100.0, &Spread::drag);
    field("spreadParachute", tr("Parachute drag:"), tr(" %"), 30.0, 100.0, &Spread::parachuteDrag);
    const bool hasCharge = std::ranges::any_of(launch_.parachutes, [](const auto& parachute) {
        return parachute.opening == rocketry::ParachuteOpening::Charge;
    });
    if (launch_.ejectionDelay && hasCharge) {
        field("spreadDelay", tr("Ejection delay:"), tr(" %"), 30.0, 100.0, &Spread::ejectionDelay);
    }
    launches_ = new QSpinBox(this);
    launches_->setObjectName(QStringLiteral("spreadLaunches"));
    launches_->setRange(10, 2000);
    launches_->setSingleStep(50);
    launches_->setValue(100);
    form->addRow(tr("Launches:"), launches_);
    left->addLayout(form);
    auto* calculate = new QPushButton(tr("Calculate"), this);
    calculate->setObjectName(QStringLiteral("spreadCalculate"));
    connect(calculate, &QPushButton::clicked, this, &LandingMapDialog::Calculate);
    left->addWidget(calculate);
    result_ = new QLabel(this);
    result_->setObjectName(QStringLiteral("spreadResult"));
    result_->setWordWrap(true);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    left->addWidget(result_);
    left->addStretch();
    auto* column = new QWidget(this);
    left->setContentsMargins(0, 0, 0, 0);
    column->setLayout(left);
    column->setFixedWidth(270);
    row->addWidget(column);
    map_ = new LandingMap(this);
    map_->setObjectName(QStringLiteral("landingMap"));
    row->addWidget(map_, 1);
    outer->addLayout(row, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    outer->addWidget(buttons);
    calculate->setDefault(true);
}

void LandingMapDialog::Calculate() {
    const int launches = launches_->value();
    std::atomic<bool> cancelled = false;
    std::atomic<int> done = 0;
    QProgressDialog progress(tr("Flying the rocket %1 times…").arg(launches), tr("Cancel"), 0, launches, this);
    progress.setObjectName(QStringLiteral("spreadProgress"));
    progress.setWindowTitle(windowTitle());
    progress.setWindowModality(Qt::WindowModal);
    progress.setAutoReset(false);
    progress.setAutoClose(false);
    connect(&progress, &QProgressDialog::canceled, this, [&cancelled]() { cancelled = true; });
    auto work = std::async(std::launch::async, [&]() {
        return rocketry::SpreadLandings(design_, motors_, launch_, spread_, launches, 1, [&done](int now) { done = now; },
                                        &cancelled);
    });
    QEventLoop loop;
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            loop.quit();
        } else if (!cancelled) {
            progress.setValue(done);
        }
    });
    poll.start(50);
    progress.show();
    loop.exec();
    auto spread = work.get();
    progress.reset();
    if (!spread) {
        if (!spread.error.empty()) {
            map_->Show({}, units_);
            result_->setText(tr("%1.").arg(QString::fromStdString(spread.error)));
        }
        return; // A cancelled one keeps the map from before.
    }
    const auto& found = spread.value;
    QStringList lines;
    lines << tr("9 of 10 launches land within %1 of the pad, and all within %2.")
                 .arg(units_.Height(found.DistanceOf(0.9)), units_.Height(found.DistanceOf(1.0)));
    lines << tr("They reach between %1 and %2 high.").arg(units_.Height(found.LowestApogee()), units_.Height(found.HighestApogee()));
    const auto hard = std::ranges::count(found.points, false, &rocketry::LandingPoint::hasOpened);
    if (launch_.parachutes.empty()) {
        lines << tr("Without a parachute, all of them fall to the ground.");
    } else if (hard > 0) {
        lines << tr("In %1 launches, shown in red, a parachute does not open before the ground.").arg(hard);
    }
    if (found.failed > 0) {
        lines << tr("%1 launches have no result, for example because the rocket stays on the pad.").arg(found.failed);
    }
    lines << tr("Gusts and parachutes that fail are not included.");
    result_->setText(lines.join(QStringLiteral("\n\n")));
    map_->Show(std::move(spread.value), units_);
}

} // namespace spark3d::ui::desktop
