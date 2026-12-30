#include "aircraft_dialogs.hpp"

#include "value_box.hpp"
#include "file_path.hpp"
#include "spark3d/aircraft/performance.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using aircraft::MassItem;
using aircraft::ReadyDesign;
using kernel::Vec3;

namespace {

constexpr double kGravity = 9.80665;

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QString Number(double value, int decimals, const QString& unit) {
    return QLocale().toString(value, 'f', decimals) + (unit.isEmpty() || unit == QStringLiteral("%") ? QString() : QStringLiteral(" ")) + unit;
}

QString Mass(double kg) {
    return kg < 1.0 ? Number(1000.0 * kg, 0, QStringLiteral("g")) : Number(kg, 2, QStringLiteral("kg"));
}

QString Link(const QUrl& to, const QString& text) {
    return QStringLiteral("<a href=\"%1\">%2</a>").arg(QString::fromLatin1(to.toEncoded()).toHtmlEscaped(), text.toHtmlEscaped());
}

QString Paragraph(const QString& html) {
    return html.isEmpty() ? QString() : QStringLiteral("<p>") + html + QStringLiteral("</p>");
}

QString Describe(const ReadyDesign& d) {
    QString html = QStringLiteral("<h3>") + Text(d.name).toHtmlEscaped() + QStringLiteral("</h3>");
    html += Paragraph(Text(d.summary).toHtmlEscaped());
    if (d.multirotor) {
        const auto& drone = *d.multirotor;
        html += Paragraph(DesignsDialog::tr("Drone with %1 motors, %2").arg(drone.motors.size()).arg(Mass(drone.massKg)));
    } else if (d.airplane) {
        const auto wing = aircraft::MeasureWing(d.airplane->shape.wings.front());
        html += Paragraph(DesignsDialog::tr("Airplane, %1, wing span %2, flies at %3")
                              .arg(Mass(d.airplane->airplane.massKg), Number(1.0e-3 * wing.value.spanMm, 2, QStringLiteral("m")),
                                   Number(d.airplane->cruiseMs, 0, QStringLiteral("m/s"))));
    }
    html += Paragraph(Text(d.notes).toHtmlEscaped());
    html += Paragraph(DesignsDialog::tr("Author: %1").arg(Text(d.author).toHtmlEscaped()));
    const QUrl license = d.licenseFile.empty() ? QUrl(Text(d.licenseLink)) : QUrl::fromLocalFile(QString::fromStdU16String(d.licenseFile.u16string()));
    html += Paragraph(DesignsDialog::tr("License: %1").arg(license.isEmpty() ? Text(d.license).toHtmlEscaped() : Link(license, Text(d.license))));
    if (!d.source.empty()) {
        html += Paragraph(DesignsDialog::tr("Source: %1").arg(Link(QUrl(Text(d.source)), Text(d.source))));
    }
    if (!d.changes.empty()) {
        html += Paragraph(DesignsDialog::tr("Changes by SPARK3D: %1").arg(Text(d.changes).toHtmlEscaped()));
    }
    return html;
}

} // namespace

DesignsDialog::DesignsDialog(const std::vector<ReadyDesign>& designs, QWidget* parent) : QDialog(parent), designs_(designs) {
    setObjectName(QStringLiteral("designsDialog"));
    setWindowTitle(tr("Open Design"));
    resize(720, 460);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("designList"));
    list_->setMaximumWidth(220);
    for (const auto& design : designs_) {
        list_->addItem(Text(design.name));
    }
    details_ = new QTextBrowser(this);
    details_->setObjectName(QStringLiteral("designDetails"));
    details_->setOpenExternalLinks(true);
    auto* halves = new QHBoxLayout;
    halves->addWidget(list_);
    halves->addWidget(details_, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    connect(list_, &QListWidget::currentRowChanged, this, &DesignsDialog::ShowDetails);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(halves, 1);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Open)->setEnabled(!designs_.empty());
    list_->setCurrentRow(0);
}

const ReadyDesign* DesignsDialog::Chosen() const {
    const int row = list_->currentRow();
    return row < 0 ? nullptr : &designs_[static_cast<std::size_t>(row)];
}

void DesignsDialog::ShowDetails() {
    const auto* design = Chosen();
    details_->setHtml(design ? Describe(*design) : QString());
}

AircraftDataDialog::AircraftDataDialog(const ReadyDesign& design, document::LengthUnit unit, QWidget* parent)
    : QDialog(parent), data_(design.data), change_(aircraft::ValuesOf(design)), unit_(unit) {
    setObjectName(QStringLiteral("aircraftDataDialog"));
    setWindowTitle(tr("Aircraft Data"));
    resize(860, 560);
    auto* about = new QLabel(this);
    about->setText(design.author.empty() ? Text(design.name) : tr("%1 by %2, license %3").arg(Text(design.name), Text(design.author), Text(design.license)));
    about->setObjectName(QStringLiteral("aircraftCredit"));

    auto* weights = new QGroupBox(tr("Weights"), this);
    masses_ = new QTableWidget(0, 5, weights);
    masses_->setObjectName(QStringLiteral("aircraftMasses"));
    const QString symbol = QLatin1String(document::SymbolOf(unit_));
    masses_->setHorizontalHeaderLabels({tr("Part"), tr("Grams"), tr("Forward, %1").arg(symbol), tr("Left, %1").arg(symbol), tr("Up, %1").arg(symbol)});
    masses_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    masses_->verticalHeader()->hide();
    masses_->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (const auto& item : change_.masses) {
        AddMass(item);
    }
    auto* add = new QPushButton(tr("Add"), weights);
    add->setObjectName(QStringLiteral("addMass"));
    auto* remove = new QPushButton(tr("Remove"), weights);
    remove->setObjectName(QStringLiteral("removeMass"));
    sum_ = new QLabel(weights);
    sum_->setObjectName(QStringLiteral("massSum"));
    auto* row = new QHBoxLayout;
    row->addWidget(add);
    row->addWidget(remove);
    row->addWidget(sum_, 1);
    auto* left = new QVBoxLayout(weights);
    left->addWidget(masses_, 1);
    left->addLayout(row);
    connect(add, &QPushButton::clicked, this, [this]() {
        AddMass({tr("Camera").toStdString(), 0.05, {}, {}});
        masses_->setCurrentCell(masses_->rowCount() - 1, 0);
        masses_->scrollToBottom();
        ShowSum();
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        if (const int at = masses_->currentRow(); at >= 0) {
            masses_->removeRow(at);
            sizes_.erase(sizes_.begin() + at);
            ShowSum();
        }
    });

    auto* drive = new QWidget(this);
    auto* right = new QVBoxLayout(drive);
    right->setContentsMargins(0, 0, 0, 0);
    const auto group = [&](const QString& title) {
        auto* box = new QGroupBox(title, drive);
        right->addWidget(box);
        return new QFormLayout(box);
    };
    const auto& battery = change_.drive.battery;
    auto* form = group(tr("Battery"));
    cells_ = new QSpinBox(this);
    cells_->setObjectName(QStringLiteral("batteryCells"));
    cells_->setRange(1, 24);
    cells_->setValue(battery.cells);
    form->addRow(tr("Cells in series:"), cells_);
    capacity_ = AddNumber(form, "batteryCapacity", tr("Capacity:"), tr(" mAh"), battery.capacityMah, 10.0, 1.0e6, 0);
    batteryResistance_ = AddNumber(form, "batteryResistance", tr("Resistance:"), tr(" mΩ"), 1000.0 * battery.resistanceOhm, 0.0, 1000.0, 1);
    const auto& motor = change_.drive.motor;
    form = group(change_.drive.motorCount > 1 ? tr("Motors, each") : tr("Motor"));
    turnsPerVolt_ = AddNumber(form, "motorKv", tr("Kv, turns per minute and volt:"), {}, motor.turnsPerVolt, 10.0, 20000.0, 0);
    resistance_ = AddNumber(form, "motorResistance", tr("Resistance:"), tr(" mΩ"), 1000.0 * motor.resistanceOhm, 0.1, 10000.0, 1);
    noLoad_ = AddNumber(form, "motorNoLoad", tr("Current without load:"), tr(" A"), motor.noLoadCurrentA, 0.0, 50.0, 2);
    mostCurrent_ = AddNumber(form, "motorMostCurrent", tr("Highest current:"), tr(" A"), motor.maxCurrentA, 0.1, 1000.0, 1);
    form = group(tr("Propeller"));
    propeller_ = AddNumber(form, "propellerDiameter", tr("Diameter:"), {}, change_.drive.propeller.diameterMm, 10.0, 5000.0, 1);
    propeller_->ShowAsLength(unit_);
    if (design.airplane) {
        form = group(tr("Flight"));
        cruise_ = AddNumber(form, "cruiseSpeed", tr("Usual speed:"), tr(" m/s"), change_.cruiseMs, 1.0, 80.0, 1);
    }
    right->addStretch();

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("aircraftMessage"));
    message_->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &AircraftDataDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* halves = new QHBoxLayout;
    halves->addWidget(weights, 1);
    halves->addWidget(drive);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(about);
    layout->addLayout(halves, 1);
    layout->addWidget(message_);
    layout->addWidget(buttons);
    ShowSum();
}

ValueBox* AircraftDataDialog::AddNumber(QFormLayout* form, const char* name, const QString& label, const QString& unit, double value,
                                              double least, double most, int decimals) {
    auto* box = new ValueBox({}, this);
    box->setObjectName(QString::fromLatin1(name));
    box->setDecimals(decimals);
    box->setRange(least, most);
    box->setSuffix(unit);
    box->setValue(value);
    form->addRow(label, box);
    return box;
}

void AircraftDataDialog::AddMass(const MassItem& item) {
    const int row = masses_->rowCount();
    masses_->insertRow(row);
    masses_->setItem(row, 0, new QTableWidgetItem(Text(item.name)));
    int column = 1;
    for (const double value : {1000.0 * item.massKg, item.at.x, item.at.y, item.at.z}) {
        auto* box = new ValueBox({}, masses_);
        box->setDecimals(1);
        box->setRange(column == 1 ? 0.0 : -1.0e4, column == 1 ? 1.0e5 : 1.0e4);
        if (column > 1) {
            box->ShowAsLength(unit_);
            box->setSuffix({}); // It is in the heading.
        }
        box->setValue(value);
        box->setButtonSymbols(QAbstractSpinBox::NoButtons);
        box->setFrame(false);
        connect(box, &QDoubleSpinBox::valueChanged, this, &AircraftDataDialog::ShowSum);
        masses_->setCellWidget(row, column++, box);
    }
    sizes_.push_back(item.size);
}

std::vector<MassItem> AircraftDataDialog::Masses() const {
    std::vector<MassItem> out;
    for (int row = 0; row < masses_->rowCount(); ++row) {
        const auto value = [&](int column) { return qobject_cast<QDoubleSpinBox*>(masses_->cellWidget(row, column))->value(); };
        out.push_back({masses_->item(row, 0)->text().toStdString(), 1.0e-3 * value(1), {value(2), value(3), value(4)}, sizes_[static_cast<std::size_t>(row)]});
    }
    return out;
}

void AircraftDataDialog::ShowSum() {
    if (sizes_.size() != static_cast<std::size_t>(masses_->rowCount()) || !sum_) {
        return; // A row is being added.
    }
    const auto sum = aircraft::AddMasses(Masses());
    const auto length = [this](double mm) { return viewport::LengthText(mm, unit_, 1); };
    sum_->setText(sum ? tr("%1, center of gravity at %2, %3, %4")
                            .arg(Mass(sum.value.massKg), length(sum.value.centerOfGravity.x), length(sum.value.centerOfGravity.y), length(sum.value.centerOfGravity.z))
                      : Text(sum.error));
}

void AircraftDataDialog::accept() {
    change_.masses = Masses();
    auto& battery = change_.drive.battery;
    battery.cells = cells_->value();
    battery.capacityMah = capacity_->value();
    battery.resistanceOhm = 1.0e-3 * batteryResistance_->value();
    auto& motor = change_.drive.motor;
    motor.turnsPerVolt = turnsPerVolt_->value();
    motor.resistanceOhm = 1.0e-3 * resistance_->value();
    motor.noLoadCurrentA = noLoad_->value();
    motor.maxCurrentA = mostCurrent_->value();
    change_.drive.propeller.diameterMm = propeller_->value();
    if (cruise_) {
        change_.cruiseMs = cruise_->value();
    }
    auto changed = aircraft::ChangeDesign(data_, change_);
    if (!changed) {
        message_->setText(Text(changed.error));
        return;
    }
    data_ = std::move(changed.value);
    QDialog::accept();
}

namespace {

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
                   {tr("Motor current at full throttle"), tr("%1 of %2").arg(Number(at.fullThrottle.motorCurrentA, 0, QStringLiteral("A")),
                                                                               Number(most, 0, QStringLiteral("A")))}};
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
                   {tr("Slowest level flight"), speedText(speeds.front().speedMs)},
                   {tr("Fastest level flight"), speedText(speeds.back().speedMs)},
                   {tr("Best glide"), tr("%1 m for each meter of height, at %2").arg(Number(best->liftToDrag, 1, {}), speedText(best->speedMs))},
                   {tr("Longest flight"), tr("%1 at %2").arg(Number(longest->minutes, 0, QStringLiteral("min")), speedText(longest->speedMs))},
                   {tr("Farthest flight"), tr("%1 at %2").arg(Number(0.06 * farthest->minutes * farthest->speedMs, 1, QStringLiteral("km")), speedText(farthest->speedMs))}};
    if (const auto trim = aircraft::FindTrim(design.airplane, design.cruiseMs)) {
        const QString at = speedText(design.cruiseMs);
        out.figures.emplace_back(tr("Throttle at %1").arg(at), Number(100.0 * trim.value.throttle, 0, QStringLiteral("%")));
        out.figures.emplace_back(tr("Elevator at %1").arg(at), Number(trim.value.elevatorDeg, 1, QStringLiteral("°")));
    } else {
        out.advice << tr("The airplane can't fly level at its usual speed of %1. %2.").arg(speedText(design.cruiseMs), Text(trim.error));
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
    figures->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    figures->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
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
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(halves, 1);
    layout->addWidget(buttons);
}

} // namespace spark3d::ui::desktop
