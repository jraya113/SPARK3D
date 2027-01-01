#include "aircraft_analysis.hpp"

#include "aircraft_texts.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "spark3d/aircraft/performance.hpp"
#include "spark3d/aircraft/stall.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "tree_csv.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace spark3d::ui::desktop {

using aircraft::ReadyDesign;
using namespace aircraft_texts;

namespace {

constexpr double kGravity = spark3d::constants::kStandardGravity;

/// What a flight takes from the battery besides the motors, and how much of it may be used.
void AddBattery(AircraftReport& out, const aircraft::Battery& battery, double otherPowerW) {
    const auto& type = aircraft::ChemistryOf(battery.type).name;
    out.figures.emplace_back(AnalysisDialog::tr("Usable part of the battery"),
                             AnalysisDialog::tr("%1 of %2 (%3)")
                                 .arg(Number(100.0 * battery.usablePart, 0, QStringLiteral("%")), Number(battery.capacityMah, 0, QStringLiteral("mAh")),
                                      QString::fromUtf8(type.data(), static_cast<qsizetype>(type.size()))));
    out.figures.emplace_back(AnalysisDialog::tr("Camera and electronics"), Number(otherPowerW, 1, QStringLiteral("W")));
}

kernel::Result<AircraftReport> AnalyzeDrone(const aircraft::Multirotor& drone) {
    using Out = kernel::Result<AircraftReport>;
    const auto hover = aircraft::EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
    if (!hover) {
        return Out::Failure(hover.error);
    }
    const auto tr = [](const char* text) { return AnalysisDialog::tr(text); };
    const auto& at = hover.value;
    const double most = drone.drive.motor.maxCurrentA;
    AircraftReport out;
    out.figures = {{tr("Weight"), Mass(drone.massKg)},
                   {tr("Hovers for"), Number(at.minutes, 1, QStringLiteral("min"))},
                   {tr("Throttle to hover"), Number(100.0 * at.hover.throttle, 0, QStringLiteral("%"))},
                   {tr("Full thrust"), Mass(at.fullThrottle.thrustN / kGravity)},
                   {tr("Thrust compared with the weight"), Number(at.thrustToWeight, 1, {})},
                   {tr("Motor speed to hover"), Number(at.hover.turnsPerMinute, 0, QStringLiteral("rpm"))},
                   {tr("Battery current to hover"), Number(at.hover.batteryCurrentA, 1, QStringLiteral("A"))},
                   {tr("Battery current at full throttle"), Number(at.fullThrottle.batteryCurrentA, 0, QStringLiteral("A"))},
                   {tr("Motor current at full throttle"), tr("%1 of %2").arg(Number(at.fullThrottle.motorCurrentA, 0, QStringLiteral("A")), Number(most, 0, QStringLiteral("A")))}};
    AddBattery(out, drone.drive.battery, drone.otherPowerW);
    if (at.thrustToWeight < 2.0) {
        out.advice << tr("The drone is weak. A thrust of twice the weight or more flies well. Use a lighter battery, larger propellers or stronger motors.");
    }
    if (at.fullThrottle.motorOverloaded) {
        out.advice << tr("At full throttle the motors draw more current than they stand. Use smaller propellers, fewer cells or motors with fewer turns per volt.");
    }
    if (at.hover.motorOverloaded) {
        out.advice << tr("Even hovering overloads the motors.");
    }
    if (const auto loads = aircraft::MeasureLoads(drone); loads.size() > 1) {
        std::vector<double> grams, minutes, throttle;
        for (const auto& load : loads) {
            grams.push_back(1000.0 * load.extraKg);
            minutes.push_back(load.hover.minutes);
            throttle.push_back(100.0 * load.hover.hover.throttle);
        }
        out.figures.emplace_back(tr("Can carry"), Mass(loads.back().extraKg));
        const QString across = tr("Extra weight in g");
        out.graphs.push_back({tr("Flight time with extra weight"), {across, QStringLiteral("g"), tr("Minutes"), QStringLiteral("min"), {}, true, 1}, grams, minutes});
        out.graphs.push_back({tr("Throttle with extra weight"), {across, QStringLiteral("g"), tr("Throttle in %"), QStringLiteral("%"), {}, true, 0}, grams, throttle});
    }
    return Out::Success(std::move(out));
}

/// Where the center of gravity lies, counted from the front of the mean wing chord.
double CenterInPercent(const aircraft::AirplaneDesign& design) {
    const auto wing = aircraft::MeasureWing(design.shape.wings.front());
    const double front = wing.value.quarterChord.x - 0.25 * wing.value.meanChordMm;
    return 100.0 * (design.airplane.centerOfGravity.x - front) / wing.value.meanChordMm;
}

kernel::Result<AircraftReport> AnalyzePlane(const aircraft::AirplaneDesign& design) {
    using Out = kernel::Result<AircraftReport>;
    const auto measured = aircraft::MeasurePerformance(design.airplane);
    if (!measured) {
        return Out::Failure(measured.error);
    }
    const auto tr = [](const char* text) { return AnalysisDialog::tr(text); };
    const auto& speeds = measured.value.speeds;
    const auto speedText = [](double value) { return Number(value, 1, QStringLiteral("m/s")); };
    const auto best = std::ranges::max_element(speeds, {}, &aircraft::SpeedPoint::liftToDrag);
    const auto longest = std::ranges::max_element(speeds, {}, &aircraft::SpeedPoint::minutes);
    const auto farthest = std::ranges::max_element(speeds, {}, [](const auto& p) { return p.minutes * p.speedMs; });
    const double margin = measured.value.staticMargin;
    AircraftReport out;
    out.figures = {{tr("Weight"), Mass(design.airplane.massKg)},
                   {tr("Weight on the wing"), Number(measured.value.wingLoadKgM2, 1, QStringLiteral("kg/m²"))},
                   {tr("Center of gravity ahead of the neutral point"), tr("%1 of the wing chord").arg(Number(100.0 * margin, 0, QStringLiteral("%")))},
                   {tr("Center of gravity behind the front of the mean wing chord"), tr("%1 of the chord").arg(Number(CenterInPercent(design), 0, QStringLiteral("%")))},
                   {tr("Slowest level flight"), speedText(speeds.front().speedMs)},
                   {tr("Fastest level flight"), speedText(speeds.back().speedMs)},
                   {tr("Best glide"), tr("%1 m for each meter of height, at %2").arg(Number(best->liftToDrag, 1, {}), speedText(best->speedMs))},
                   {tr("Longest flight"), tr("%1 at %2").arg(Number(longest->minutes, 0, QStringLiteral("min")), speedText(longest->speedMs))},
                   {tr("Farthest flight"), tr("%1 at %2").arg(Number(0.06 * farthest->minutes * farthest->speedMs, 1, QStringLiteral("km")), speedText(farthest->speedMs))}};
    if (const auto trim = aircraft::FindTrim(design.airplane, design.cruiseMs)) {
        const QString at = speedText(design.cruiseMs);
        out.figures.emplace_back(tr("Throttle at %1").arg(at), Number(100.0 * trim.value.throttle, 0, QStringLiteral("%")));
        out.figures.emplace_back(tr("Elevator at %1").arg(at), Number(trim.value.elevatorDeg, 1, QStringLiteral("°")));
        const auto& drive = trim.value.drive;
        out.figures.emplace_back(tr("Battery power at %1").arg(at), Number(drive.batteryCurrentA * drive.batteryVoltage, 0, QStringLiteral("W")));
    } else {
        out.advice << tr("The airplane can't fly level at its usual speed of %1. %2.").arg(speedText(design.cruiseMs), Text(trim.error));
    }
    AddBattery(out, design.airplane.drive.battery, design.airplane.otherPowerW);
    if (const auto stall = aircraft::EstimateStall(design.shape.wings.front(), design.airplane.massKg)) {
        const auto before = std::ranges::find(out.figures, tr("Slowest level flight"), &std::pair<QString, QString>::first);
        out.figures.insert(before, {tr("Stall speed, estimated"), speedText(stall.value.speedMs)});
        if (design.cruiseMs < 1.2 * stall.value.speedMs) {
            out.advice << tr("The usual speed is close to the stall speed of %1. Fly faster, use a larger wing or save weight.").arg(speedText(stall.value.speedMs));
        }
    }
    if (margin < 0.0) {
        out.advice << tr("The airplane is unstable and turns over. Move weight forward, for example the battery.");
    } else if (margin < 0.05) {
        out.advice << tr("The airplane is hardly stable and hard to fly by hand. Move some weight forward.");
    } else if (margin > 0.35) {
        out.advice << tr("The nose is heavy, so the elevator must work hard. Move some weight back.");
    }
    std::vector<double> ms, power, minutes, glide;
    for (const auto& point : speeds) {
        ms.push_back(point.speedMs);
        power.push_back(point.powerW);
        minutes.push_back(point.minutes);
        glide.push_back(point.liftToDrag);
    }
    const auto graph = [&](const QString& name, const QString& up, const QString& unit, const std::vector<double>& values, int decimals) {
        out.graphs.push_back({name, {tr("Speed in m/s"), QStringLiteral("m/s"), up, unit, {}, true, decimals}, ms, values});
    };
    graph(tr("Flight time by speed"), tr("Minutes"), QStringLiteral("min"), minutes, 1);
    graph(tr("Power by speed"), tr("Watts from the battery"), QStringLiteral("W"), power, 0);
    graph(tr("Lift compared with drag by speed"), tr("Lift / drag"), {}, glide, 1);
    return Out::Success(std::move(out));
}

} // namespace

kernel::Result<AircraftReport> Analyze(const ReadyDesign& design) {
    return design.airplane ? AnalyzePlane(*design.airplane) : AnalyzeDrone(*design.multirotor);
}

QList<QStringList> TableOf(const AircraftReport& report) {
    QList<QStringList> rows;
    for (const auto& [name, value] : report.figures) {
        rows << QStringList{name, value};
    }
    for (const auto& advice : report.advice) {
        rows << QStringList{AnalysisDialog::tr("Advice"), advice};
    }
    const auto number = [](const std::vector<double>& values, std::size_t i) { return i < values.size() ? QString::number(values[i], 'g', 6) : QString(); };
    for (const auto& graph : report.graphs) {
        rows << QStringList{} << QStringList{graph.name} << QStringList{graph.axes.across, graph.axes.up};
        for (std::size_t i = 0; i < graph.across.size(); ++i) {
            rows << QStringList{number(graph.across, i), number(graph.up, i)};
        }
    }
    return rows;
}

AnalysisDialog::AnalysisDialog(const QString& title, const AircraftReport& report, QWidget* parent) : QDialog(parent), report_(report) {
    setObjectName(QStringLiteral("analysisDialog"));
    setWindowTitle(title);
    resize(900, 480);
    auto* figures = new QTableWidget(static_cast<int>(report_.figures.size()), 2, this);
    figures->setObjectName(QStringLiteral("aircraftFigures"));
    figures->horizontalHeader()->hide();
    figures->verticalHeader()->hide();
    figures->setEditTriggers(QAbstractItemView::NoEditTriggers);
    figures->setSelectionMode(QAbstractItemView::NoSelection);
    figures->setFocusPolicy(Qt::NoFocus);
    figures->setAlternatingRowColors(true);
    int row = 0;
    for (const auto& [name, value] : report_.figures) {
        figures->setItem(row, 0, new QTableWidgetItem(name));
        figures->setItem(row++, 1, new QTableWidgetItem(value));
    }
    figures->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    figures->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); // Long ones take two lines.
    auto* advice = new QLabel(report_.advice.join(QStringLiteral("\n\n")), this);
    advice->setObjectName(QStringLiteral("aircraftAdvice"));
    advice->setWordWrap(true);
    advice->setVisible(!report_.advice.isEmpty());
    auto* left = new QVBoxLayout;
    left->addWidget(figures, 1);
    left->addWidget(advice);

    choice_ = new QComboBox(this);
    choice_->setObjectName(QStringLiteral("aircraftGraphChoice"));
    graph_ = new CircuitGraph(this);
    graph_->setObjectName(QStringLiteral("aircraftGraph"));
    for (const auto& graph : report_.graphs) {
        choice_->addItem(graph.name);
    }
    const auto show = [this]() {
        const int at = choice_->currentIndex();
        if (at >= 0) {
            const auto& graph = report_.graphs[static_cast<std::size_t>(at)];
            graph_->SetAxes(graph.axes);
            graph_->Show(&graph.across, {{graph.axes.up, CircuitGraph::LineColor(0), &graph.up}});
        }
    };
    connect(choice_, &QComboBox::currentIndexChanged, this, show);
    show();
    auto* right = new QVBoxLayout;
    right->addWidget(choice_);
    right->addWidget(graph_, 1);
    choice_->setVisible(!report_.graphs.empty());
    graph_->setVisible(!report_.graphs.empty());

    auto* halves = new QHBoxLayout;
    halves->addLayout(left, 1);
    halves->addLayout(right, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* save = buttons->addButton(tr("Export CSV..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("aircraftExport"));
    save->setAutoDefault(false);
    connect(save, &QPushButton::clicked, this, &AnalysisDialog::Export);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    exported_ = new QLabel(this);
    exported_->setObjectName(QStringLiteral("aircraftExported"));
    exported_->setWordWrap(true);
    exported_->hide();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(halves, 1);
    layout->addWidget(exported_);
    layout->addWidget(buttons);
}

void AnalysisDialog::Export() {
    QString name = windowTitle() + QStringLiteral(".csv");
    name.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|])")), QStringLiteral("-")); // Not allowed in names of files
    const QString file = files::SaveFileName(this, tr("Export Analysis"), name, tr("CSV Files (*.csv)"));
    if (file.isEmpty()) {
        return;
    }
    const auto written = WritePickedText(file, AsCsv(TableOf(report_)));
    exported_->setText(written ? tr("Exported %1").arg(ShownFile(file)) : tr("%1 was not written. %2").arg(ShownFile(file), Text(written.error)));
    exported_->show();
}

} // namespace spark3d::ui::desktop
