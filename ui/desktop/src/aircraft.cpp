#include "aircraft.hpp"

#include "aircraft_analysis.hpp"
#include "aircraft_dialogs.hpp"
#include "drive_fields.hpp"
#include "file_path.hpp"
#include "flight_player.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/aircraft/own_design.hpp"
#include "spark3d/aircraft/performance.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QEventLoop>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressDialog>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <memory>
#include <sstream>
#include <utility>

namespace spark3d::ui::desktop {

using aircraft::FlightPlan;
using aircraft::Maneuver;
using aircraft::PlannedFlight;
using aircraft::ReadyDesign;

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

/// Does the work on another thread, while a window says what is going on. It can't be stopped half
/// way, so there is no Cancel button.
template <typename Work>
auto RunBeside(QWidget* parent, const QString& title, const QString& text, Work work) {
    QProgressDialog progress(text, QString(), 0, 0, parent);
    progress.setObjectName(QStringLiteral("aircraftProgress"));
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    auto running = std::async(std::launch::async, std::move(work));
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (running.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            loop.quit();
        }
    });
    poll.start(20);
    progress.show();
    loop.exec();
    return running.get();
}

void Collect(const std::vector<io::AssemblyNode>& nodes, std::vector<kernel::Shape>& into) {
    for (const auto& node : nodes) {
        if (node.children.empty()) {
            into.push_back(node.shape);
        }
        Collect(node.children, into);
    }
}

using Features = std::vector<document::FeatureNode>;

kernel::Result<Features> MakeFeatures(const ReadyDesign& design) {
    using Out = kernel::Result<Features>;
    std::vector<aircraft::NamedShape> bodies;
    if (design.airplane) {
        auto made = aircraft::MakeAirplaneBodies(design);
        if (!made) {
            return Out::Failure(made.error);
        }
        bodies = std::move(made.value);
    }
    if (const auto size = aircraft::DroneSizeOf(design.data)) {
        auto made = aircraft::MakeDroneBodies(*size);
        if (!made) {
            return Out::Failure(made.error);
        }
        bodies = std::move(made.value);
    }
    for (const auto& part : design.parts) {
        const auto file = io::ReadExactFile(part.file);
        if (!file) {
            return Out::Failure(part.name + ": " + file.error);
        }
        std::vector<kernel::Shape> shapes;
        Collect(file.value.roots, shapes);
        for (const auto& place : part.places) {
            for (const auto& shape : shapes) {
                const auto placed = aircraft::PlacePart(shape, place);
                auto turned = placed ? aircraft::TurnToFlight(design, placed.value) : placed;
                if (!turned) {
                    return Out::Failure(part.name + ": " + turned.error);
                }
                bodies.push_back({part.name, std::move(turned.value)});
            }
        }
    }
    Features out;
    for (const auto& body : bodies) {
        const auto brep = kernel::KernelAdapter::SerializeBrep(body.shape);
        if (!brep) {
            return Out::Failure(body.name + ": " + brep.error);
        }
        document::FeatureNode f;
        f.type = document::FeatureType::ImportedBody;
        const auto same = std::count_if(bodies.begin(), bodies.end(), [&](const auto& b) { return b.name == body.name; });
        f.name = same > 1 ? body.name + " " + std::to_string(1 + std::count_if(out.begin(), out.end(), [&](const auto& o) {
                                return o.name.starts_with(body.name + " ");
                            }))
                          : body.name;
        f.importedBrep = std::make_shared<const std::string>(brep.value);
        out.push_back(std::move(f));
    }
    return out.empty() ? Out::Failure("The design has no parts") : Out::Success(std::move(out));
}

/// The document of a design. Its bodies are called as in the design, and its sizes show in `unit`.
document::DocumentState ReadyDocument(Features features, document::LengthUnit unit) {
    auto state = document::DocumentOf(std::move(features));
    document::BrowserNotes notes;
    for (const auto& f : state.features) {
        notes.bodyNames[f.outputBodyId] = f.name;
    }
    state.records[std::string(document::kBrowserRecord)] = document::BrowserRecord(notes);
    document::SetUnit(state, unit);
    return state;
}

QString NameOf(Maneuver maneuver) {
    switch (maneuver) {
    case Maneuver::Hover: return Aircraft::tr("Hover");
    case Maneuver::UpAndDown: return Aircraft::tr("Climb and come down");
    case Maneuver::Square: return Aircraft::tr("Square");
    case Maneuver::Circle: return Aircraft::tr("Circle");
    case Maneuver::Straight: return Aircraft::tr("Straight, without steering");
    case Maneuver::Climb: return Aircraft::tr("Climb");
    case Maneuver::Glide: return Aircraft::tr("Glide with the motor off");
    }
    return {};
}

QString DescriptionOf(Maneuver maneuver) {
    switch (maneuver) {
    case Maneuver::Hover: return Aircraft::tr("Climbs to the height and stays there.");
    case Maneuver::UpAndDown: return Aircraft::tr("Climbs to the height and comes back down.");
    case Maneuver::Square: return Aircraft::tr("Flies along a square and stops at each corner. The size is its side.");
    case Maneuver::Circle: return Aircraft::tr("Flies one circle to the right. The size is its diameter.");
    case Maneuver::Straight: return Aircraft::tr("Nobody steers, which shows whether the airplane is stable.");
    case Maneuver::Climb: return Aircraft::tr("The autopilot climbs and then flies level. The size is the height it gains.");
    case Maneuver::Glide: return Aircraft::tr("Glides down to the ground, at most for 2 minutes.");
    }
    return {};
}

bool HasSize(Maneuver maneuver) {
    return maneuver == Maneuver::Square || maneuver == Maneuver::Circle || maneuver == Maneuver::Climb;
}

} // namespace

Aircraft::Aircraft(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {}

std::vector<RibbonGroup> Aircraft::BuildRibbon(QWidget* parent) {
    const auto button = [&](const char* name, const QString& text, const char* icon, void (Aircraft::*run)(), const QString& tip) {
        return MakeLargeButton(parent, {QString::fromLatin1(name), text, QString::fromLatin1(icon),
                                        [this, run]() { ParameterDialog::RunCommand(this, [this, run]() { (this->*run)(); }); }, tip});
    };
    return {{tr("Design"),
             {button("newDroneButton", tr("New\nDrone"), "aircraft-new-drone", &Aircraft::OnNewDrone,
                     tr("Makes a drone from your own dimensions")),
              button("newAirplaneButton", tr("New\nAirplane"), "aircraft-new-airplane", &Aircraft::OnNewAirplane,
                     tr("Makes an airplane from your own dimensions")),
              button("openAircraftButton", tr("Open\nDesign"), "aircraft-open", &Aircraft::OnOpenDesign,
                     tr("Starts from a ready drone or airplane")),
              button("aircraftDataButton", tr("Aircraft\nData"), "aircraft-data", &Aircraft::OnData,
                     tr("Changes the weights, motor, propeller and battery"))}},
            {tr("Flight"),
             {button("analyzeAircraftButton", tr("Analyze"), "aircraft-analyze", &Aircraft::OnAnalyze,
                     tr("Shows how long, how fast and how safely the aircraft flies")),
              button("flyAircraftButton", tr("Fly"), "aircraft-fly", &Aircraft::OnFly,
                     tr("Simulates a flight and plays it in the 3D view"))}}};
}

void Aircraft::ShowTab(bool open) {
    if (!open) {
        StopFlight();
    }
}

void Aircraft::ModelChanged() {
    StopFlight();
}

std::filesystem::path Aircraft::DesignsFolder() const {
    if (!workspace_.designsFolder_.empty()) {
        return workspace_.designsFolder_;
    }
    const QDir app(QCoreApplication::applicationDirPath());
    // On Linux the app lies in "bin", beside the folder with the designs.
    for (const auto* place : {"designs", "../designs"}) {
        if (const QString folder = app.absoluteFilePath(QString::fromLatin1(place)); QDir(folder).exists()) {
            return ToPath(QDir::cleanPath(folder));
        }
    }
    return ToPath(app.absoluteFilePath(QStringLiteral("designs")));
}

void Aircraft::OnNewDrone() {
    // The numbers of the drone that is open, so that it can be changed.
    auto size = aircraft::DroneSizeOf(workspace_.aircraftData_).value_or(aircraft::DroneSize{});
    ParameterDialog panel(tr("New Drone"), &workspace_);
    const auto* name = panel.AddText(QStringLiteral("aircraftName"), tr("Name:"), Text(size.name));
    constexpr int kMotors[] = {4, 6, 8, 10, 12};
    auto* motors = panel.AddChoice(QStringLiteral("motorCount"), tr("Motors:"), {QStringLiteral("4"), QStringLiteral("6"), QStringLiteral("8"), QStringLiteral("10"), QStringLiteral("12")});
    motors->setCurrentIndex((size.motorCount - 4) / 2);
    auto* layout = panel.AddChoice(QStringLiteral("motorLayout"), tr("Front:"), {tr("Between arms (X)"), tr("On an arm (+)")});
    layout->setCurrentIndex(size.motorInFront ? 1 : 0);
    const auto* diagonal = panel.AddLength(QStringLiteral("droneDiagonal"), tr("Motor to motor:"), size.diagonalMm, 60.0, 3000.0);
    const DriveFields drive(panel, size.propellerMm, size.pitchMm, size.blades, size.battery);
    const auto* cells = panel.AddCount(QStringLiteral("batteryCells"), tr("Battery cells:"), size.cells, 1, 14);
    const auto* capacity = panel.AddNumber(QStringLiteral("batteryCapacity"), tr("Capacity:"), tr(" mAh"), size.capacityMah, 50.0, 100000.0, 0);
    const auto* load = panel.AddNumber(QStringLiteral("aircraftLoad"), tr("Load:"), tr(" g"), 1000.0 * size.payloadKg, 0.0, 50000.0, 0);
    const auto* thrust = panel.AddRatio(QStringLiteral("thrustToWeight"), tr("Thrust / weight:"), size.thrustToWeight, 1.5, 12.0);
    auto* note = panel.AddNote(QStringLiteral("aircraftNote"));
    const auto make = [&]() {
        size = {name->text().trimmed().toStdString(), kMotors[std::max(0, motors->currentIndex())], diagonal->value(), layout->currentIndex() == 1,
                drive.Diameter(), cells->value(), capacity->value(), load->value() / 1000.0, thrust->value(),
                drive.Pitch(), drive.Blades(), drive.Battery()};
        return aircraft::NewDrone(size);
    };
    const auto show = [&]() {
        const auto data = make();
        const auto design = data ? aircraft::ParseDesign(data.value) : kernel::Result<ReadyDesign>::Failure(data.error);
        if (!design) {
            note->setText(Text(design.error) + QLatin1Char('.'));
            return;
        }
        const auto& drone = *design.value.multirotor;
        const auto hover = aircraft::EstimateHover(drone.drive, drone.massKg, drone.otherPowerW);
        const QLocale locale;
        note->setText(hover ? tr("Weighs %1 kg, hovers for %2 min. Motors: %3 Kv.")
                                  .arg(locale.toString(drone.massKg, 'f', 2), locale.toString(hover.value.minutes, 'f', 0),
                                       locale.toString(drone.drive.motor.turnsPerVolt, 'f', 0))
                            : Text(hover.error) + QLatin1Char('.'));
    };
    show();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
    panel.SetCheck([&]() -> QString {
        if (name->text().trimmed().isEmpty()) {
            return tr("The drone needs a name.");
        }
        const auto data = make();
        return data ? QString() : Text(data.error) + QLatin1Char('.');
    });
    if (panel.Run()) {
        OpenOwn(make().value);
    }
}

void Aircraft::OnNewAirplane() {
    auto size = aircraft::AirplaneSizeOf(workspace_.aircraftData_).value_or(aircraft::AirplaneSize{});
    ParameterDialog panel(tr("New Airplane"), &workspace_);
    const auto* name = panel.AddText(QStringLiteral("aircraftName"), tr("Name:"), Text(size.name));
    const auto* span = panel.AddLength(QStringLiteral("wingSpan"), tr("Wing span:"), size.spanMm, 300.0, 10000.0);
    const auto* root = panel.AddLength(QStringLiteral("rootChord"), tr("Wing depth, middle:"), size.rootChordMm, 40.0, 2000.0);
    const auto* tip = panel.AddLength(QStringLiteral("tipChord"), tr("Wing depth, tip:"), size.tipChordMm, 30.0, 2000.0);
    const auto* sweep = panel.AddAngle(QStringLiteral("wingSweep"), tr("Sweep:"), size.sweepDeg, -20.0, 35.0);
    const auto* dihedral = panel.AddAngle(QStringLiteral("wingDihedral"), tr("Rise to the tip:"), size.dihedralDeg, -5.0, 15.0);
    const auto* airfoil = panel.AddText(QStringLiteral("wingAirfoil"), tr("NACA airfoil:"), Text(size.airfoil));
    auto* place = panel.AddChoice(QStringLiteral("wingPlace"), tr("Wing:"), {tr("On top of the body"), tr("Below the body")});
    place->setCurrentIndex(size.lowWing ? 1 : 0);
    const auto* length = panel.AddLength(QStringLiteral("bodyLength"), tr("Length:"), size.lengthMm, 250.0, 8000.0);
    const auto* width = panel.AddLength(QStringLiteral("bodyWidth"), tr("Body width:"), size.bodyWidthMm, 15.0, 1000.0);
    const DriveFields drive(panel, size.propellerMm, size.pitchMm, size.blades, size.battery);
    const auto* cells = panel.AddCount(QStringLiteral("batteryCells"), tr("Battery cells:"), size.cells, 1, 14);
    const auto* capacity = panel.AddNumber(QStringLiteral("batteryCapacity"), tr("Capacity:"), tr(" mAh"), size.capacityMah, 50.0, 100000.0, 0);
    const auto* load = panel.AddNumber(QStringLiteral("aircraftLoad"), tr("Load:"), tr(" g"), 1000.0 * size.payloadKg, 0.0, 50000.0, 0);
    auto* note = panel.AddNote(QStringLiteral("aircraftNote"));
    const auto make = [&]() {
        size = {name->text().trimmed().toStdString(), span->value(), root->value(), tip->value(), sweep->value(), dihedral->value(),
                airfoil->text().trimmed().toStdString(), place->currentIndex() == 1, length->value(), width->value(), drive.Diameter(),
                cells->value(), capacity->value(), load->value() / 1000.0, drive.Pitch(), drive.Blades(), drive.Battery()};
        return aircraft::NewAirplane(size);
    };
    const auto show = [&]() {
        const auto data = make();
        const auto design = data ? aircraft::ParseDesign(data.value) : kernel::Result<ReadyDesign>::Failure(data.error);
        if (!design) {
            note->setText(Text(design.error) + QLatin1Char('.'));
            return;
        }
        const auto& airplane = *design.value.airplane;
        const auto& masses = design.value.masses;
        const auto weight = std::find_if(masses.begin(), masses.end(), [](const auto& m) { return m.name == "Weight in the nose"; });
        const QLocale locale;
        QString text = tr("Weighs %1 kg, flies at %2 m/s. Motor: %3 Kv.")
                           .arg(locale.toString(airplane.airplane.massKg, 'f', 2), locale.toString(airplane.cruiseMs, 'f', 1),
                                locale.toString(airplane.airplane.drive.motor.turnsPerVolt, 'f', 0));
        if (weight != masses.end()) {
            text += QLatin1Char(' ') + tr("It needs %1 g in the nose for its balance. A larger battery helps.").arg(locale.toString(1000.0 * weight->massKg, 'f', 0));
        }
        note->setText(text);
    };
    show();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
    connect(airfoil, &QLineEdit::textChanged, &panel, show);
    panel.SetCheck([&]() -> QString {
        if (name->text().trimmed().isEmpty()) {
            return tr("The airplane needs a name.");
        }
        const auto data = make();
        return data ? QString() : Text(data.error) + QLatin1Char('.');
    });
    if (panel.Run()) {
        OpenOwn(make().value);
    }
}

void Aircraft::OpenOwn(const std::string& data) {
    const auto design = aircraft::ParseDesign(data);
    if (!design) {
        workspace_.Refuse(Text(design.error));
        return;
    }
    Open(design.value);
}

void Aircraft::OnOpenDesign() {
    const auto designs = aircraft::ReadDesigns(DesignsFolder());
    if (!designs) {
        workspace_.Refuse(Text(designs.error));
        return;
    }
    DesignsDialog dialog(designs.value, &workspace_);
    if (dialog.exec() == QDialog::Accepted && dialog.Chosen()) {
        Open(*dialog.Chosen());
    }
}

bool Aircraft::Open(const ReadyDesign& design) {
    auto features = RunBeside(&workspace_, tr("Open Design"), tr("Making the parts of %1…").arg(Text(design.name)),
                              [&design]() { return MakeFeatures(design); });
    if (!features) {
        workspace_.Refuse(tr("%1 was not opened. %2").arg(Text(design.name), Text(features.error)));
        return false;
    }
    const auto load = [&, unit = workspace_.Unit()]() {
        workspace_.ClearDocument(tr("Aircraft%1"));
        if (!design.name.empty()) {
            workspace_.documentName_ = Text(design.name);
        }
        const auto loaded = workspace_.session_.LoadState(ReadyDocument(std::move(features.value), unit));
        if (!loaded.ok) {
            workspace_.Refuse(tr("%1 was not opened. %2").arg(Text(design.name), Text(loaded.error)));
        }
        return loaded.ok;
    };
    if (!workspace_.InNewTab(load)) {
        return false;
    }
    workspace_.aircraftData_ = design.data;
    plan_.reset();
    if (!design.id.empty()) {
        workspace_.MarkSaved(); // Opening a ready design again costs nothing, so there is nothing to lose yet.
    }
    emit workspace_.DocumentMutated();
    workspace_.ribbon_->setCurrentIndex(workspace_.aircraftTabIndex_); // Its commands are the next step.
    workspace_.GoHome(false);
    emit workspace_.StatusMessage(design.author.empty() ? tr("Made %1. Analyze shows how well it flies.").arg(Text(design.name)) : tr("Opened %1 by %2, license %3.").arg(Text(design.name), Text(design.author), Text(design.license)));
    return true;
}

std::optional<ReadyDesign> Aircraft::Current() {
    if (workspace_.aircraftData_.empty()) {
        workspace_.Refuse(tr("This document is not an aircraft. Open or make one first."));
        return std::nullopt;
    }
    auto design = aircraft::ParseDesign(workspace_.aircraftData_);
    if (!design) {
        workspace_.Refuse(Text(design.error));
        return std::nullopt;
    }
    return std::move(design.value);
}

void Aircraft::OnData() {
    const auto design = Current();
    if (!design) {
        return;
    }
    AircraftDataDialog dialog(*design, workspace_.Unit(), &workspace_);
    if (dialog.exec() == QDialog::Accepted) {
        StopFlight();
        workspace_.aircraftData_ = dialog.Data();
        workspace_.UpdateDocumentTitle();
        emit workspace_.StatusMessage(tr("Changed the data of the aircraft."));
    }
}

bool Aircraft::AddAirflow(ReadyDesign& design) {
    if (!design.airplane) {
        return true;
    }
    auto& airplane = *design.airplane;
    const auto& center = airplane.airplane.centerOfGravity;
    std::ostringstream key;
    key.precision(17);
    key << center.x << ' ' << center.y << ' ' << center.z << ' ' << airplane.cruiseMs;
    for (const auto& wing : airplane.shape.wings) {
        const auto& at = wing.rootLeadingEdge;
        key << " wing " << at.x << ' ' << at.y << ' ' << at.z << ' ' << wing.incidenceDeg;
        for (const auto& s : wing.stations) {
            key << ' ' << s.spanMm << ' ' << s.chordMm << ' ' << s.leadingEdgeMm << ' ' << s.twistDeg << ' ' << s.dihedralDeg << ' ' << s.airfoil.name;
        }
    }
    if (!airflow_ || airflowOf_ != key.str()) {
        auto program = workspace_.airflowProgram_;
        if (program.empty()) {
#ifdef Q_OS_WIN
            constexpr const char* kProgram = "/spark3d-aerodynamics.exe";
#else
            constexpr const char* kProgram = "/spark3d-aerodynamics";
#endif
            program = ToPath(QCoreApplication::applicationDirPath() + QString::fromLatin1(kProgram));
        }
        aircraft::Airflow air;
        air.speedMs = airplane.cruiseMs;
        air.anglesDeg = {-3.0, 0.0, 3.0, 6.0, 8.0};
        auto done = RunBeside(&workspace_, tr("Analyze"), tr("Calculating the air around the wings. This takes about a minute…"),
                              [&]() { return aircraft::AnalyzeAirplane(program, airplane.shape, center, air); });
        if (!done) {
            workspace_.Refuse(Text(done.error));
            return false;
        }
        airflow_ = std::move(done.value);
        airflowOf_ = key.str();
    }
    airplane.airplane.air = *airflow_;
    return true;
}

void Aircraft::OnAnalyze() {
    auto design = Current();
    if (!design || !AddAirflow(*design)) {
        return;
    }
    const auto report = Analyze(*design);
    if (!report) {
        workspace_.Refuse(Text(report.error));
        return;
    }
    AnalysisDialog(tr("Analysis of %1").arg(Text(design->name)), report.value, &workspace_).exec();
}

bool Aircraft::AskForPlan(const ReadyDesign& design) {
    const bool drone = design.multirotor.has_value();
    if (!plan_ || planIsForDrone_ != drone) {
        plan_ = drone ? FlightPlan{Maneuver::Square, 5.0, 10.0, 5.0} : FlightPlan{Maneuver::Circle, 50.0, 0.0, design.airplane->cruiseMs};
        planIsForDrone_ = drone;
    }
    const auto maneuvers = aircraft::ManeuversFor(design);
    ParameterDialog panel(tr("Fly"), &workspace_);
    QStringList names;
    int chosen = 0;
    for (std::size_t i = 0; i < maneuvers.size(); ++i) {
        names << NameOf(maneuvers[i]);
        chosen = maneuvers[i] == plan_->maneuver ? static_cast<int>(i) : chosen;
    }
    auto* maneuver = panel.AddChoice(QStringLiteral("maneuver"), tr("Flight:"), names);
    maneuver->setCurrentIndex(chosen);
    auto* note = panel.AddNote(QStringLiteral("maneuverNote"));
    const auto* height = panel.AddNumber(QStringLiteral("flightHeight"), tr("Height:"), tr(" m"), plan_->heightM, 1.0, 2000.0, 1);
    auto* size = panel.AddNumber(QStringLiteral("flightSize"), tr("Size:"), tr(" m"), std::max(1.0, plan_->sizeM), 1.0, 5000.0, 1);
    const auto* speed = panel.AddNumber(QStringLiteral("flightSpeed"), tr("Speed:"), tr(" m/s"), plan_->speedMs, 0.5, 80.0, 1);
    const auto* wind = panel.AddNumber(QStringLiteral("windSpeed"), tr("Wind:"), tr(" m/s"), plan_->windMs, 0.0, 30.0, 1);
    const auto* from = panel.AddNumber(QStringLiteral("windFrom"), tr("Wind from:"), tr(" deg"), plan_->windFromDeg, 0.0, 360.0, 0);
    auto* about = panel.AddNote(QStringLiteral("windNote"));
    about->setText(tr("0 deg is wind from ahead, 90 deg from the right, as seen at the start."));
    const auto now = [&]() { return maneuvers[static_cast<std::size_t>(std::max(0, maneuver->currentIndex()))]; };
    const auto show = [&]() {
        note->setText(DescriptionOf(now()));
        panel.SetShown(size, HasSize(now()));
    };
    const auto suggest = [&]() {
        if (!drone && now() == Maneuver::Circle) {
            size->setValue(std::ceil(1.3 * aircraft::SmallestCircleM(speed->value())));
        } else if (!drone && now() == Maneuver::Climb) {
            size->setValue(20.0);
        }
    };
    if (plan_->sizeM <= 0.0) {
        suggest();
    }
    show();
    connect(maneuver, &QComboBox::currentIndexChanged, &panel, [&]() {
        suggest();
        show();
    });
    panel.SetCheck([&]() -> QString {
        if (const double least = aircraft::SmallestCircleM(speed->value()); !drone && now() == Maneuver::Circle && size->value() < least) {
            return tr("At this speed the circle must be at least %1 m across.").arg(QLocale().toString(std::ceil(least)));
        }
        return {};
    });
    if (!panel.Run()) {
        return false;
    }
    plan_ = FlightPlan{now(), height->value(), size->value(), speed->value(), wind->value(), from->value()};
    return true;
}

void Aircraft::OnFly() {
    auto design = Current();
    if (!design || !workspace_.RequireBodies()) {
        return;
    }
    StopFlight();
    if (!AskForPlan(*design) || !AddAirflow(*design)) {
        return;
    }
    auto flight = RunBeside(&workspace_, tr("Fly"), tr("Simulating the flight…"),
                            [&design, plan = *plan_]() { return aircraft::FlyPlan(*design, plan); });
    if (!flight) {
        workspace_.Refuse(Text(flight.error));
        return;
    }
    if (flight.value.record.size() < 2) {
        workspace_.Refuse(tr("The flight ended at once. %1").arg(Text(flight.value.problem)));
        return;
    }
    Play(*design, std::move(flight.value));
}

void Aircraft::Play(const ReadyDesign& design, PlannedFlight flight) {
    if (!workspace_.viewport_) {
        return;
    }
    if (!dock_) {
        dock_ = new QDockWidget(tr("Flight"), &workspace_);
        dock_->setObjectName(QStringLiteral("flightDock"));
        dock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        player_ = new FlightPlayer(dock_);
        dock_->setWidget(player_);
        workspace_.addDockWidget(Qt::BottomDockWidgetArea, dock_);
        connect(player_, &FlightPlayer::CloseRequested, this, &Aircraft::StopFlight);
    }
    std::vector<std::string> bodies;
    for (const auto& body : workspace_.session_.ListBodies()) {
        bodies.push_back(body.id);
    }
    const double seconds = flight.record.back().time;
    double highest = 0.0;
    double fastest = 0.0;
    for (const auto& at : flight.record) {
        highest = std::max(highest, at.heightAboveGround);
        fastest = std::max(fastest, at.airspeed);
    }
    const QString problem = Text(flight.problem);
    workspace_.ClearError();
    dock_->show();
    player_->Play(workspace_.viewport_, std::move(bodies), aircraft::CenterInFlight(design), std::move(flight));
    const QLocale locale;
    if (problem.isEmpty()) {
        emit workspace_.StatusMessage(tr("Flew for %1 s, up to %2 m high and %3 m/s fast.")
                                          .arg(locale.toString(seconds, 'f', 0), locale.toString(highest, 'f', 1), locale.toString(fastest, 'f', 1)));
    } else {
        workspace_.Refuse(tr("The flight ended after %1 s. %2.").arg(locale.toString(seconds, 'f', 1), problem));
    }
}

void Aircraft::StopFlight() {
    if (player_ && player_->IsShown()) {
        player_->Stop();
        dock_->hide();
    }
}

} // namespace spark3d::ui::desktop
