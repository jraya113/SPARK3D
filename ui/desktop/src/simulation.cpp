#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QComboBox>
#include <QEventLoop>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::LoadKind;
using simulation::StudyKind;
using simulation::SupportKind;

namespace {

constexpr int kRoleStudy = Qt::UserRole + 20; // The study of a row in the browser
constexpr int kRoleItem = Qt::UserRole + 21;  // The support, load or local size of the study
constexpr int kItemContacts = -4;              // Rows that stand for no support or load
constexpr int kItemSurroundings = -5;
constexpr int kItemFirstPart = -100;           // The material of the second body. The ones after it count down
constexpr int kFrameMs = 40;
constexpr int kFlowLines = 60;
constexpr int kCutAcrossY = 3;                // In the list of places where a flow is shown

/// The study without what does not change its results.
simulation::Study WithoutNames(simulation::Study s) {
    s.name.clear();
    s.id = 0;
    for (auto& support : s.supports) {
        support.name.clear();
    }
    for (auto& load : s.loads) {
        load.name.clear();
    }
    for (auto& contact : s.contacts) {
        contact.name.clear();
    }
    return s;
}

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

Simulation::Simulation(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {
    animation_.setInterval(kFrameMs);
    connect(&animation_, &QTimer::timeout, this, &Simulation::NextFrame);
}

// --- Ribbon ---

std::vector<RibbonGroup> Simulation::BuildRibbon(QWidget* parent) {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                          [this, run]() { ParameterDialog::RunCommand(&workspace_, run); }, tip};
    };
    const auto choice = [](QWidget* owner, const char* name, const QString& tip) {
        auto* box = new QComboBox(owner);
        box->setObjectName(QString::fromLatin1(name));
        box->setToolTip(tip);
        box->setMinimumWidth(150);
        box->setFocusPolicy(Qt::NoFocus);
        return box;
    };
    const auto column = [](QWidget* owner) {
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(3);
        return layout;
    };

    auto* newStudy = MakeLargeButton(parent, command("newStudyButton", tr("New\nStudy"), "new-study",
                                                     tr("Starts a simulation of one body, or of several that touch"), [this]() { OnNewStudy(); }));
    auto* studyColumn = new QWidget(parent);
    auto* studyLayout = column(studyColumn);
    studies_ = choice(studyColumn, "studyChoice", tr("The study that is shown"));
    studyLayout->addWidget(studies_);
    studyLayout->addStretch();
    connect(studies_, &QComboBox::activated, this, [this]() { SetActive(studies_->currentData().toInt()); });
    auto* studyEdits = MakeSmallButtons(
        parent, {command("editStudyButton", tr("Edit Study"), "study-settings", tr("Changes the name, the kind and the bodies of the study"),
                         [this]() { OnEditStudy(); }),
                 command("copyStudyButton", tr("Copy Study"), "copy-study", tr("Makes a second study with the same loads and supports"),
                         [this]() { OnCopyStudy(); }),
                 command("deleteStudyButton", tr("Delete Study"), "delete-study", tr("Removes the study from the document"),
                         [this]() { OnDeleteStudy(editor_.Get().active); })});
    auto* material = MakeLargeButton(parent, command("studyMaterialButton", tr("Study\nMaterial"), "study-material",
                                                     tr("Says how stiff, strong and heavy the body is, and how it carries heat"),
                                                     [this]() { OnMaterial(); }));
    auto* contacts = MakeLargeButton(parent, command("contactsButton", tr("Contacts"), "study-contacts",
                                                     tr("Says what happens where parts touch: glued, sliding, or able to come apart"),
                                                     [this]() { OnContacts(); }));
    auto* printing = MakeLargeButton(parent, command("studyPrintingButton", tr("3D\nPrinting"), "study-printing",
                                                     tr("Says how the body is 3D printed: which way up, and how it is filled"),
                                                     [this]() { OnPrinting(); }));

    auto* printTools = MakeSmallButtons(
        parent, {command("printDirectionButton", tr("Best Direction"), "print-direction", tr("Compares the ways to lay the body on the print bed, and finds the strongest"),
                         [this]() { OnPrintDirection(); }),
                 command("reinforceButton", tr("Reinforce"), "print-reinforce", tr("Adds infill and walls until the part is strong enough"),
                         [this]() { OnReinforce(); }),
                 command("slicerFileButton", tr("Save for Slicer"), "print-slicer", tr("Saves the body with its infill for PrusaSlicer, OrcaSlicer, Bambu Studio or Cura"),
                         [this]() { OnSaveForSlicer(); })});

    const auto support = [this, command](SupportKind kind, const char* name, const char* icon, const QString& tip) {
        return command(name, tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { OnSupport(kind); });
    };
    auto* fixed = MakeLargeButton(parent, support(SupportKind::Fixed, "fixedSupportButton", "support-fixed", tr("Holds faces so that they cannot move")));
    auto* otherSupports = MakeSmallButtons(
        parent, {support(SupportKind::Frictionless, "frictionlessSupportButton", "support-frictionless", tr("Lets faces slide, but not lift off or sink in")),
                 support(SupportKind::Pin, "pinSupportButton", "support-pin", tr("Holds a round face the way a pin or a bearing does")),
                 support(SupportKind::Displacement, "displacementSupportButton", "support-displacement", tr("Moves faces by a given distance"))});

    const auto load = [this, command](LoadKind kind, const char* name, const char* icon, const QString& tip) {
        return command(name, tr(simulation::TitleOf(kind)), icon, tip, [this, kind]() { OnLoad(kind); });
    };
    auto* force = MakeLargeButton(parent, load(LoadKind::Force, "forceLoadButton", "load-force", tr("Pushes or pulls on faces")));
    auto* loads1 = MakeSmallButtons(
        parent, {load(LoadKind::Pressure, "pressureLoadButton", "load-pressure", tr("Presses against faces, as a gas or a liquid does")),
                 load(LoadKind::Bearing, "bearingLoadButton", "load-bearing", tr("Pushes on one side of a hole, as a shaft in it does")),
                 load(LoadKind::Moment, "momentLoadButton", "load-moment", tr("Twists faces around an axis"))});
    auto* loads2 = MakeSmallButtons(
        parent, {load(LoadKind::Gravity, "gravityLoadButton", "load-gravity", tr("Adds the weight of the body itself")),
                 load(LoadKind::Spin, "spinLoadButton", "load-spin", tr("Turns the whole body fast, which pulls it outward")),
                 load(LoadKind::Warming, "warmingLoadButton", "load-warming", tr("Warms or cools the whole body, so that it grows or shrinks"))});
    auto* impact = MakeLargeButton(parent, load(LoadKind::Speed, "impactButton", "load-impact", tr("Lets the bodies fall on a floor or hit each other")));
    auto* heat1 = MakeSmallButtons(
        parent, {load(LoadKind::Temperature, "temperatureLoadButton", "heat-temperature", tr("Keeps faces at a temperature")),
                 load(LoadKind::HeatFlow, "heatFlowLoadButton", "heat-flow", tr("Sends heat into faces")),
                 load(LoadKind::Convection, "convectionLoadButton", "heat-convection", tr("Cools or warms faces with air or a liquid"))});
    auto* heat2 = MakeSmallButtons(
        parent, {load(LoadKind::HeatSource, "heatSourceLoadButton", "heat-source", tr("Makes heat inside the body, as a resistor does")),
                 load(LoadKind::HeatSpot, "heatSpotLoadButton", "heat-spot", tr("Sends heat into a round spot of a face, as a part on it does"))});
    auto* wind = MakeLargeButton(parent, load(LoadKind::Wind, "windButton", "flow-wind", tr("Lets a gas or a liquid flow around the body")));
    auto* flows = MakeSmallButtons(
        parent, {load(LoadKind::FlowSpeed, "flowSpeedButton", "flow-speed", tr("Sets how fast the fluid comes in or goes out through a hole")),
                 load(LoadKind::FlowVolume, "flowVolumeButton", "flow-volume", tr("Sets how many liters per minute come in or go out through a hole")),
                 load(LoadKind::FlowPressure, "flowPressureButton", "flow-pressure", tr("Sets the pressure at a hole, or leaves it open"))});
    auto* fan = MakeLargeButton(parent, load(LoadKind::Fan, "fanButton", "cooling-fan", tr("Blows air through a round opening, to cool the parts")));
    auto* fluid = MakeLargeButton(parent, command("fluidButton", tr("Fluid"), "flow-fluid", tr("Chooses the gas or liquid that flows, or says how warm the air around parts is"),
                                                  [this]() { OnFluid(); }));

    auto* meshTools = MakeSmallButtons(
        parent, {command("meshSettingsButton", tr("Mesh Settings"), "mesh-settings", tr("Sets the size of the elements that the body is divided into"),
                         [this]() { OnMeshSettings(); }),
                 command("localSizeButton", tr("Local Size"), "mesh-local", tr("Uses smaller elements on some faces, for exact results there"),
                         [this]() { OnLocalSize(); })});
    auto* solve = MakeLargeButton(parent, command("solveButton", tr("Simulate"), "simulate",
                                                  tr("Calculates the results of the study"), [this]() { OnSolve(); }));

    auto* lighter = MakeLargeButton(parent, command("lighterShapesButton", tr("Lighter\nShapes"), "study-lighter",
                                                    tr("Finds shapes that carry the loads with less material"), [this]() { OnLighterShapes(); }));

    auto* resultColumn = new QWidget(parent);
    auto* resultLayout = column(resultColumn);
    quantity_ = choice(resultColumn, "resultChoice", tr("What the colors show"));
    step_ = choice(resultColumn, "resultStepChoice", tr("Which shape or which moment of a print is shown"));
    scale_ = choice(resultColumn, "resultScaleChoice", tr("How much the movement is enlarged"));
    scale_->addItems({tr("Enlarged movement"), tr("Enlarged 3 times more"), tr("Actual movement"), tr("No movement")});
    flowView_ = choice(resultColumn, "flowViewChoice", tr("Where the flow is shown"));
    flowView_->addItems({tr("Flow lines"), tr("Walls"), tr("Cut across X"), tr("Cut across Y"), tr("Cut across Z")});
    cut_ = new QSlider(Qt::Horizontal, resultColumn);
    cut_->setObjectName(QStringLiteral("flowCutSlider"));
    cut_->setToolTip(tr("Moves the cut through the flow"));
    cut_->setRange(1, 99);
    cut_->setValue(50);
    cut_->setFocusPolicy(Qt::NoFocus);
    for (auto* box : {quantity_, step_, scale_, flowView_}) {
        resultLayout->addWidget(box);
        connect(box, &QComboBox::activated, this, [this, box]() {
            // The fluid stands still at the walls, so only the pressure is worth showing there. Parts have a temperature.
            const int temperature = quantity_->findData(static_cast<int>(simulation::Quantity::Temperature));
            const int pressure = temperature >= 0 ? temperature : quantity_->findData(static_cast<int>(simulation::Quantity::FlowPressure));
            const auto* solved = CurrentResult();
            if (solved && solved->result.cooling && quantity_->currentIndex() == temperature) { // The one of the air is another quantity.
                if (box == flowView_ && flowView_->currentIndex() != 1) {
                    quantity_->setCurrentIndex(quantity_->findData(static_cast<int>(simulation::Quantity::AirTemperature)));
                } else if (box == quantity_) {
                    flowView_->setCurrentIndex(1);
                }
            }
            if (box == flowView_ && flowView_->currentIndex() == 1) {
                quantity_->setCurrentIndex(pressure);
            } else if (box == quantity_ && pressure >= 0 && quantity_->currentIndex() != pressure && flowView_->currentIndex() == 1) {
                flowView_->setCurrentIndex(0);
            }
            cut_->setEnabled(flowView_->currentIndex() > 1);
            UpdateView();
        });
    }
    resultLayout->addWidget(cut_);
    connect(cut_, &QSlider::valueChanged, this, [this]() { UpdateView(); });
    partColumn_ = new QWidget(parent);
    auto* partLayout = column(partColumn_);
    part_ = choice(partColumn_, "resultPartChoice", tr("Shows one part alone, for example to see where the others touch it"));
    partLayout->addWidget(part_);
    partLayout->addStretch();
    connect(part_, &QComboBox::activated, this, [this]() { UpdateView(); });
    curve_ = MakeLargeButton(parent, command("forceCurveButton", tr("Force\nCurve"), "impact-curve", tr("Shows how the force of the impact grows and fades"),
                                             [this]() { OnForceCurve(); }));
    const auto toggle = [this](QWidget* buttons, const char* name, bool on) {
        auto* button = buttons->findChild<QToolButton*>(QString::fromLatin1(name));
        button->setCheckable(true);
        button->setChecked(on);
        connect(button, &QToolButton::toggled, this, [this]() {
            if (!updating_) {
                UpdateView();
            }
        });
        return button;
    };
    auto* display = MakeSmallButtons(
        parent, {{QStringLiteral("showResultsButton"), tr("Show Results"), QStringLiteral("results-show"), {}, tr("Shows the results, or the model with its loads")},
                 {QStringLiteral("animateButton"), tr("Animate"), QStringLiteral("results-animate"), {}, tr("Moves the body back and forth")},
                 {QStringLiteral("extremesButton"), tr("Min and Max"), QStringLiteral("results-extremes"), {}, tr("Marks the places with the lowest and the highest value")}});
    auto* display2 = MakeSmallButtons(
        parent, {{QStringLiteral("meshLinesButton"), tr("Mesh Lines"), QStringLiteral("results-mesh"), {}, tr("Draws the edges of the elements")},
                 command("reportButton", tr("Report"), "study-report", tr("Saves the study and its results as a web page or a PDF file"),
                         [this]() { OnReport(); }),
                 command("compareStudiesButton", tr("Compare"), "study-compare", tr("Shows the results of two studies side by side"),
                         [this]() { OnCompare(); })});
    show_ = toggle(display, "showResultsButton", true);
    animate_ = toggle(display, "animateButton", false);
    extremes_ = toggle(display, "extremesButton", true);
    mesh_ = toggle(display2, "meshLinesButton", false);
    report_ = display2->findChild<QToolButton*>(QStringLiteral("reportButton"));

    const auto find = [](std::initializer_list<QWidget*> owners, const char* name) {
        for (auto* owner : owners) {
            auto* self = qobject_cast<QToolButton*>(owner);
            if (self && self->objectName() == QLatin1String(name)) {
                return self;
            }
            if (auto* child = owner->findChild<QToolButton*>(QString::fromLatin1(name))) {
                return child;
            }
        }
        return static_cast<QToolButton*>(nullptr);
    };
    for (const auto& [kind, name] : {std::pair{SupportKind::Fixed, "fixedSupportButton"}, std::pair{SupportKind::Frictionless, "frictionlessSupportButton"},
                                     std::pair{SupportKind::Pin, "pinSupportButton"}, std::pair{SupportKind::Displacement, "displacementSupportButton"}}) {
        supportButtons_.emplace_back(kind, find({fixed, otherSupports}, name));
    }
    for (const auto& [kind, name] :
         {std::pair{LoadKind::Force, "forceLoadButton"}, std::pair{LoadKind::Pressure, "pressureLoadButton"},
          std::pair{LoadKind::Bearing, "bearingLoadButton"}, std::pair{LoadKind::Moment, "momentLoadButton"},
          std::pair{LoadKind::Gravity, "gravityLoadButton"}, std::pair{LoadKind::Spin, "spinLoadButton"},
          std::pair{LoadKind::Warming, "warmingLoadButton"}, std::pair{LoadKind::Temperature, "temperatureLoadButton"},
          std::pair{LoadKind::HeatFlow, "heatFlowLoadButton"}, std::pair{LoadKind::Convection, "convectionLoadButton"},
          std::pair{LoadKind::HeatSource, "heatSourceLoadButton"}, std::pair{LoadKind::HeatSpot, "heatSpotLoadButton"},
          std::pair{LoadKind::Wind, "windButton"}, std::pair{LoadKind::Speed, "impactButton"},
          std::pair{LoadKind::FlowSpeed, "flowSpeedButton"}, std::pair{LoadKind::FlowVolume, "flowVolumeButton"},
          std::pair{LoadKind::FlowPressure, "flowPressureButton"}, std::pair{LoadKind::Fan, "fanButton"}}) {
        loadButtons_.emplace_back(kind, find({force, loads1, loads2, impact, heat1, heat2, wind, flows, fan}, name));
    }
    materialButton_ = find({material}, "studyMaterialButton");
    contactsButton_ = find({contacts}, "contactsButton");
    printingButton_ = find({printing}, "studyPrintingButton");
    printTools_ = {find({printTools}, "printDirectionButton"), find({printTools}, "reinforceButton"), find({printTools}, "slicerFileButton")};
    fluidButton_ = find({fluid}, "fluidButton");
    localSize_ = find({meshTools}, "localSizeButton");
    UpdateRibbon();
    return {{tr("Study"), {newStudy, studyColumn, studyEdits}, true},
            {tr("Parts"), {material, contacts}},
            {tr("3D Printing"), {printing, printTools}},
            {tr("Supports"), {fixed, otherSupports}, true},
            {tr("Loads"), {force, loads1, loads2, impact}, true},
            {tr("Heat"), {heat1, heat2}},
            {tr("Flow"), {wind, flows, fan, fluid}},
            {tr("Mesh"), {meshTools}},
            {tr("Solve"), {solve, lighter}, true},
            {tr("Results"), {resultColumn, partColumn_, curve_, display, display2}, true}};
}

void Simulation::UpdateRibbon() {
    updating_ = true;
    const auto& book = editor_.Get();
    const auto* study = book.Active();
    {
        const QSignalBlocker quiet(studies_);
        studies_->clear();
        for (const auto& s : book.studies) {
            studies_->addItem(Text(s.name), s.id);
        }
        studies_->setCurrentIndex(studies_->findData(book.active));
        studies_->setEnabled(!book.studies.empty());
    }
    // Without a study, a load or support starts one for stress.
    const auto kind = study ? study->kind : StudyKind::Stress;
    for (const auto& [support, button] : supportButtons_) {
        button->setEnabled(simulation::Accepts(kind, support));
    }
    for (const auto& [load, button] : loadButtons_) {
        button->setEnabled(study ? simulation::Accepts(kind, load) : true);
    }
    materialButton_->setEnabled(kind != StudyKind::Flow);
    contactsButton_->setEnabled(simulation::TakesMoreParts(kind) && kind != StudyKind::Cooling);
    printingButton_->setEnabled(simulation::UsesPrinting(kind));
    for (auto* button : printTools_) {
        button->setEnabled(simulation::UsesPrinting(kind) && kind != StudyKind::Warping);
    }
    localSize_->setEnabled(kind != StudyKind::Flow && kind != StudyKind::Cooling);
    fluidButton_->setEnabled(!study || kind == StudyKind::Flow || kind == StudyKind::Cooling);
    fluidButton_->setText(kind == StudyKind::Cooling ? tr("Surroundings") : tr("Fluid"));

    const auto* solved = CurrentResult();
    const QSignalBlocker quietQuantity(quantity_);
    const QSignalBlocker quietStep(step_);
    const auto wanted = quantity_->currentData();
    const int stepBefore = std::max(0, step_->currentIndex());
    const QSignalBlocker quietPart(part_);
    const auto partBefore = part_->currentData();
    part_->clear();
    quantity_->clear();
    step_->clear();
    if (solved) {
        const auto& result = solved->result;
        const bool modes = result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
        for (const auto q : simulation::QuantitiesOf(result, 0)) {
            quantity_->addItem(modes ? tr("Movement") : tr(simulation::TitleOf(q)), static_cast<int>(q));
        }
        quantity_->setCurrentIndex(std::max(0, quantity_->findData(wanted)));
        for (std::size_t i = 0; modes && i < result.steps.size(); ++i) {
            const QString value = Text(simulation::NumberText(result.steps[i].value));
            step_->addItem(result.study.kind == StudyKind::Vibration ? tr("Shape %1: %2 Hz").arg(i + 1).arg(value)
                                                                     : tr("Shape %1: factor %2").arg(i + 1).arg(value));
        }
        for (std::size_t i = 0; result.impact && i < result.steps.size(); ++i) {
            step_->addItem(i == 0 ? tr("Highest of all moments") : tr("After %1 ms").arg(Text(simulation::NumberText(result.steps[i].value))));
        }
        if (result.warp) {
            step_->addItems({tr("Off the print bed"), tr("Still on the print bed")});
        }
        if (simulation::ShowsUnloaded(result.study) && result.steps.size() == 2) {
            step_->addItems({tr("With the load"), tr("After the load is gone")});
        }
        step_->setCurrentIndex(std::min(stepBefore, step_->count() - 1));
        if (result.parts.size() > 1) {
            part_->addItem(tr("All parts"));
            for (const auto& part : result.parts) {
                part_->addItem(Text(part.name), Text(part.bodyId));
            }
            part_->setCurrentIndex(std::max(0, part_->findData(partBefore)));
        }
    }
    const bool moves = solved && !solved->result.steps.front().displacement.empty();
    quantity_->setEnabled(solved);
    step_->setVisible(step_->count() > 0);
    partColumn_->setVisible(part_->count() > 0);
    curve_->setVisible(solved && solved->result.impact);
    const bool cools = solved && solved->result.cooling;
    const bool flows = cools || (solved && solved->result.flow);
    flowView_->setItemText(1, cools ? tr("Parts") : tr("Walls"));
    if (cools && (quantity_->currentData().toInt() == static_cast<int>(simulation::Quantity::Temperature)) != (flowView_->currentIndex() == 1)) {
        const QSignalBlocker quietView(flowView_);
        flowView_->setCurrentIndex(1);
        quantity_->setCurrentIndex(quantity_->findData(static_cast<int>(simulation::Quantity::Temperature)));
    }
    scale_->setVisible(!flows);
    scale_->setEnabled(moves);
    flowView_->setVisible(flows);
    cut_->setVisible(flows);
    cut_->setEnabled(flowView_->currentIndex() > 1);
    for (auto* button : {show_, extremes_, mesh_, report_}) {
        button->setEnabled(solved);
    }
    animate_->setEnabled(moves);
    if (!moves) {
        animate_->setChecked(false);
    }
    updating_ = false;
}

// --- The document ---

void Simulation::Reset() {
    editor_.Reset();
    saved_ = {};
    results_.clear();
    Changed();
}

std::string Simulation::Save() const {
    return editor_.Get().studies.empty() ? std::string() : simulation::Serialize(editor_.Get());
}

std::string Simulation::Load(const std::string& text) {
    Reset();
    if (text.empty()) {
        return {};
    }
    auto book = simulation::Parse(text);
    if (!book) {
        return book.error;
    }
    editor_.Reset(std::move(book.value));
    MarkSaved();
    Changed();
    return {};
}

void Simulation::Exchange(Content& with) {
    ClearResult();
    std::swap(editor_, with.editor);
    std::swap(saved_, with.saved);
    std::swap(results_, with.results);
    if (studies_) {
        UpdateRibbon();
    }
}

bool Simulation::IsModified() const {
    auto now = editor_.Get();
    now.active = saved_.active; // Looking at another study is no change.
    return now != saved_;
}

void Simulation::MarkSaved() {
    saved_ = editor_.Get();
}

const simulation::Study* Simulation::Find(int id) const {
    const auto& studies = editor_.Get().studies;
    const auto it = std::find_if(studies.begin(), studies.end(), [id](const auto& s) { return s.id == id; });
    return it == studies.end() ? nullptr : &*it;
}

void Simulation::Store(Study study, int nextId, const QString& message) {
    auto book = editor_.Get();
    const auto it = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == study.id; });
    book.active = study.id;
    book.nextId = std::max(book.nextId, nextId);
    if (it == book.studies.end()) {
        book.studies.push_back(std::move(study));
    } else {
        *it = std::move(study);
    }
    editor_.Set(std::move(book));
    Changed();
    if (!message.isEmpty()) {
        emit workspace_.StatusMessage(message);
    }
}

void Simulation::Add(Study study, const QString& message) {
    int next = editor_.Get().nextId;
    study.id = next++;
    for (auto& support : study.supports) {
        support.id = next++;
    }
    for (auto& load : study.loads) {
        load.id = next++;
    }
    Store(std::move(study), next, message);
}

void Simulation::SetActive(int id) {
    editor_.Activate(id);
    Changed();
}

void Simulation::Changed() {
    if (!studies_) {
        return; // The ribbon does not exist yet.
    }
    UpdateRibbon();
    workspace_.RefreshFromDocument(); // Also calls ModelChanged
}

void Simulation::ModelChanged() {
    UpdateView();
}

void Simulation::Undo(bool redo) {
    if (redo ? editor_.Redo() : editor_.Undo()) {
        Changed();
        return;
    }
    emit workspace_.StatusMessage(redo ? tr("There is nothing to redo in the simulation.")
                                       : tr("There is nothing to undo in the simulation. Open another tab to undo changes of the model."));
}

std::optional<simulation::Study> Simulation::CurrentStudy() {
    if (const auto* study = editor_.Get().Active()) {
        return *study;
    }
    if (!editor_.Get().studies.empty()) {
        SetActive(editor_.Get().studies.front().id);
        return *editor_.Get().Active();
    }
    OnNewStudy();
    const auto* study = editor_.Get().Active();
    return study ? std::optional(*study) : std::nullopt;
}

// --- Browser ---

void Simulation::AddToBrowser(QTreeWidgetItem* root,
                              const std::function<QTreeWidgetItem*(QTreeWidgetItem*, const QString&, const QString&)>& add) {
    const auto& book = editor_.Get();
    const auto row = [&](QTreeWidgetItem* parent, const QString& text, const QString& icon, int study, int item) {
        auto* added = add(parent, text, icon);
        added->setData(0, kRoleStudy, study);
        added->setData(0, kRoleItem, item);
        return added;
    };
    const auto warn = [](QTreeWidgetItem* item, const QString& reason) {
        item->setForeground(0, CurrentTheme().error);
        item->setToolTip(0, reason);
    };
    const auto lost = [this](const Study& study, const std::vector<std::string>& faces) {
        return std::any_of(faces.begin(), faces.end(),
                           [&](const std::string& id) { return !FaceIndex(study, id); });
    };
    const QString gone = tr("A face of this no longer exists. Double-click and pick the faces again.");
    for (const auto& study : book.studies) {
        auto* top = row(root, Text(study.name), QStringLiteral("new-study"), study.id, 0);
        top->setToolTip(0, tr("%1 study of %2").arg(tr(simulation::TitleOf(study.kind)),
                                                    study.rocketId.empty() ? NamesOf(study) : tr("the whole rocket")));
        if (study.id == book.active) {
            QFont font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
        }
        if (!HasShape(study)) {
            warn(top, study.others.empty() ? tr("The body of this study no longer exists. Right-click and choose Edit Study.")
                                           : tr("A body of this study no longer exists. Right-click and choose Edit Study."));
        }
        if (study.kind == StudyKind::Flow) {
            row(top, Text(study.fluid.name), QStringLiteral("flow-fluid"), study.id, -1);
        } else {
            const auto bodies = simulation::BodiesOf(study);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const auto& material = simulation::MaterialOf(study, i).name;
                const QString name = material.empty() ? tr("No material") : Text(material);
                row(top, bodies.size() == 1 ? name : tr("%1: %2").arg(workspace_.NameOfPart(bodies[i]), name), QStringLiteral("study-material"), study.id,
                    i == 0 ? -1 : kItemFirstPart + 1 - static_cast<int>(i));
            }
        }
        const auto solved = results_.find(study.id);
        const bool isNew = solved != results_.end() && !IsOutOfDate(study.id);
        if (study.kind == StudyKind::Cooling) {
            row(top, tr("Air at %1 °C").arg(Text(simulation::NumberText(study.air.celsius))), QStringLiteral("flow-fluid"), study.id, kItemSurroundings);
        }
        if (!study.others.empty() && study.kind != StudyKind::Cooling) {
            const auto pair = [this](const std::array<std::string, 2>& bodies) {
                return tr("%1 and %2").arg(workspace_.NameOfPart(bodies[0]), workspace_.NameOfPart(bodies[1]));
            };
            auto* usual = row(top, tr("Where parts touch: %1").arg(tr(simulation::TitleOf(study.contact))), QStringLiteral("study-contacts"), study.id, kItemContacts);
            std::vector<QTreeWidgetItem*> own;
            for (const auto& contact : study.contacts) {
                own.push_back(row(top, tr("%1: %2").arg(pair(contact.bodyIds), tr(simulation::TitleOf(contact.kind))), QStringLiteral("study-contacts"), study.id, contact.id));
                own.back()->setToolTip(0, Text(simulation::Describe(contact)));
            }
            if (isNew) {
                for (const auto& contact : solved->second.result.contacts) {
                    const double force = std::hypot(contact.force.x, contact.force.y, contact.force.z);
                    const auto same = std::ranges::find_if(study.contacts, [&contact](const simulation::Contact& c) {
                        return c.bodyIds == contact.bodyIds || (c.bodyIds[0] == contact.bodyIds[1] && c.bodyIds[1] == contact.bodyIds[0]);
                    });
                    const bool usually = same == study.contacts.end();
                    row(usually ? usual : own[static_cast<std::size_t>(same - study.contacts.begin())],
                        tr("%1: %2 N").arg(pair(contact.bodyIds), Text(simulation::NumberText(force))), QStringLiteral("load-force"), study.id,
                        usually ? kItemContacts : same->id)
                        ->setToolTip(0, tr("The force that passes from one part to the other"));
                }
            }
        }
        if (study.printing.on && simulation::UsesPrinting(study.kind)) {
            row(top, study.printing.IsSolid() ? tr("3D printed, solid") : (study.printing.denser.IsEmpty() ? tr("3D printed, %1 % infill") : tr("3D printed, %1 % infill and more")).arg(Text(simulation::NumberText(100.0 * study.printing.infill))),
                QStringLiteral("study-printing"), study.id, -3)
                ->setToolTip(0, Text(simulation::Describe(study.printing)));
        }
        for (const auto& s : study.supports) {
            auto* item = row(top, Text(s.name), IconOf(s.kind), study.id, s.id);
            item->setToolTip(0, Text(simulation::Describe(s)));
            if (lost(study, s.faceIds)) {
                warn(item, gone);
            }
        }
        for (const auto& l : study.loads) {
            QString name = Text(l.name);
            if (isNew) {
                const auto& spots = solved->second.result.spots;
                if (const auto spot = std::ranges::find(spots, l.id, &simulation::SpotTemperature::loadId); spot != spots.end()) {
                    name = tr("%1: %2 °C").arg(name, QLocale().toString(spot->celsius, 'f', 1));
                }
            }
            auto* item = row(top, name, IconOf(l.kind), study.id, l.id);
            item->setToolTip(0, Text(simulation::Describe(l)));
            if (lost(study, l.faceIds)) {
                warn(item, gone);
            }
        }
        for (const auto& size : study.localSizes) {
            auto* item = row(top, tr("Elements of %1").arg(viewport::LengthText(size.size, workspace_.Unit())), QStringLiteral("mesh-local"), study.id, size.id);
            if (lost(study, size.faceIds)) {
                warn(item, gone);
            }
        }
        if (results_.contains(study.id)) {
            const bool old = IsOutOfDate(study.id);
            auto* item = row(top, old ? tr("Results (out of date)") : tr("Results"), QStringLiteral("results-show"), study.id, -2);
            if (const auto drag = simulation::DragOf(results_.at(study.id).result); drag && !study.rocketId.empty()) {
                item->setText(0, tr("%1: %2 N of drag").arg(item->text(0), Text(simulation::NumberText(drag->force))));
            }
            if (old) {
                warn(item, tr("The study or the body has changed. Press Simulate again."));
            }
        }
    }
}

bool Simulation::OpenBrowserItem(const QTreeWidgetItem* item) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    // The tree must not be rebuilt while it reports the click.
    QMetaObject::invokeMethod(this, [this, study, part]() {
        workspace_.SelectRibbonTabByName(DesktopWorkspace::tr("Simulate"));
        SetActive(study);
        if (part > 0) {
            ParameterDialog::RunCommand(&workspace_, [this, study, part]() { EditItem(study, part); });
        } else if (part == -1) {
            const auto* opened = Find(study);
            const bool flows = opened && opened->kind == StudyKind::Flow;
            ParameterDialog::RunCommand(&workspace_, [this, flows]() { flows ? OnFluid() : OnMaterial(); });
        } else if (part == kItemContacts) {
            ParameterDialog::RunCommand(&workspace_, [this]() { OnContacts(); });
        } else if (part == kItemSurroundings) {
            ParameterDialog::RunCommand(&workspace_, [this]() { OnSurroundings(); });
        } else if (part <= kItemFirstPart) {
            ParameterDialog::RunCommand(&workspace_, [this, part]() { OnMaterial(kItemFirstPart + 1 - part); });
        } else if (part == -3) {
            ParameterDialog::RunCommand(&workspace_, [this]() { OnPrinting(); });
        } else if (part == -2) {
            show_->setChecked(true);
        }
    }, Qt::QueuedConnection);
    return true;
}

bool Simulation::DeleteBrowserItem(const QTreeWidgetItem* item) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    if (part >= 0) {
        ParameterDialog::RunCommand(&workspace_, [this, study, part]() { part > 0 ? DeleteItem(study, part) : OnDeleteStudy(study); });
    }
    return true;
}

bool Simulation::ShowBrowserMenu(const QTreeWidgetItem* item, const QPoint& at) {
    if (!item || !item->data(0, kRoleStudy).isValid()) {
        return false;
    }
    const int study = item->data(0, kRoleStudy).toInt();
    const int part = item->data(0, kRoleItem).toInt();
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(&workspace_, command); };
    };
    QMenu menu(&workspace_);
    if (part == 0) {
        menu.addAction(tr("Show Study"), this, [this, item]() { OpenBrowserItem(item); });
        menu.addAction(tr("Edit Study"), this, run([this, study]() {
            SetActive(study);
            OnEditStudy();
        }));
        menu.addAction(tr("Copy Study"), this, run([this, study]() {
            SetActive(study);
            OnCopyStudy();
        }));
        menu.addSeparator();
        menu.addAction(tr("Delete"), this, run([this, study]() { OnDeleteStudy(study); }));
    } else {
        menu.addAction(part == -2 ? tr("Show") : tr("Edit"), this, [this, item]() { OpenBrowserItem(item); });
        if (part > 0) {
            menu.addAction(tr("Delete"), this, run([this, study, part]() { DeleteItem(study, part); }));
        }
    }
    menu.exec(at);
    return true;
}

// --- What a study is about ---

std::vector<std::string> Simulation::RocketBodies(const Study& study) const {
    std::vector<std::string> bodies;
    if (study.rocketId.empty()) {
        return bodies;
    }
    const auto features = workspace_.session_.ListFeatures();
    const auto rockets = document::RocketsOf(features);
    const auto rocket = std::ranges::find(rockets, study.rocketId, &document::Rocket::noseFeatureId);
    if (rocket == rockets.end()) {
        return bodies;
    }
    const auto all = workspace_.session_.ListBodies();
    for (const auto& feature : features) {
        if (feature.outputBodyId.empty() || std::ranges::find(rocket->featureIds, feature.id) == rocket->featureIds.end()) {
            continue;
        }
        for (const auto& body : all) {
            if (body.id == feature.outputBodyId || body.id.starts_with(feature.outputBodyId + ".")) {
                bodies.push_back(body.id);
            }
        }
    }
    return bodies;
}

bool Simulation::HasShape(const Study& study) const {
    if (!study.rocketId.empty()) {
        return !RocketBodies(study).empty();
    }
    const auto bodies = simulation::BodiesOf(study);
    return std::ranges::all_of(bodies, [this](const auto& id) { return static_cast<bool>(workspace_.session_.GetBodyShape(id)); });
}

kernel::Result<kernel::Shape> Simulation::ShapeOfPart(const Study& study, const std::string& bodyId) const {
    return bodyId == study.bodyId ? ShapeOf(study) : workspace_.session_.GetBodyShape(bodyId);
}

std::vector<std::shared_ptr<const kernel::ShapeImpl>> Simulation::ShapesOf(const Study& study) const {
    std::vector<std::shared_ptr<const kernel::ShapeImpl>> shapes;
    for (const auto& id : simulation::BodiesOf(study)) {
        const auto shape = ShapeOfPart(study, id);
        if (!shape) {
            return {};
        }
        shapes.push_back(shape.value.Impl());
    }
    return shapes;
}

QString Simulation::NamesOf(const Study& study) const {
    constexpr qsizetype kMost = 3;
    QStringList names;
    for (const auto& id : simulation::BodiesOf(study)) {
        names << workspace_.NameOfPart(id);
    }
    if (names.size() == 1) {
        return names.front();
    }
    if (names.size() > kMost) {
        return tr("%1 and %2 more").arg(names.first(kMost - 1).join(QStringLiteral(", "))).arg(names.size() - kMost + 1);
    }
    const QString last = names.takeLast();
    return tr("%1 and %2").arg(names.join(QStringLiteral(", ")), last);
}

std::optional<int> Simulation::FaceIndex(const Study& study, const std::string& key) const {
    const auto face = simulation::BodyAndFace(study, key);
    return workspace_.session_.ResolveFaceIndex(face.bodyId, face.faceId);
}

kernel::Result<kernel::Shape> Simulation::ShapeOf(const Study& study) const {
    if (study.rocketId.empty()) {
        return workspace_.session_.GetBodyShape(study.bodyId);
    }
    std::vector<std::shared_ptr<const kernel::ShapeImpl>> bodies;
    for (const auto& id : RocketBodies(study)) {
        if (const auto shape = workspace_.session_.GetBodyShape(id)) {
            bodies.push_back(shape.value.Impl());
        }
    }
    if (bodies.empty()) {
        return kernel::Result<kernel::Shape>::Failure("The rocket no longer exists");
    }
    if (const auto known = outsides_.find(study.rocketId); known != outsides_.end() && known->second.bodies == bodies) {
        return known->second.shape;
    }
    const auto rockets = document::RocketsOf(workspace_.session_.ListFeatures());
    const auto rocket = std::ranges::find(rockets, study.rocketId, &document::Rocket::noseFeatureId);
    auto& made = outsides_[study.rocketId];
    made = {std::move(bodies), document::OutsideOf(*rocket)};
    return made.shape;
}

// --- Solving ---

bool Simulation::IsOutOfDate(int studyId) const {
    const auto it = results_.find(studyId);
    const auto* study = Find(studyId);
    if (it == results_.end() || !study) {
        return true;
    }
    return ShapesOf(*study) != it->second.shapes || WithoutNames(*study) != WithoutNames(it->second.result.study);
}

const Simulation::Solved* Simulation::CurrentResult() const {
    const auto it = results_.find(editor_.Get().active);
    return it == results_.end() || it->second.result.steps.empty() ? nullptr : &it->second;
}

std::optional<simulation::RunRequest> Simulation::RequestFor(const Study& study) {
    simulation::RunRequest request;
    request.study = study;
    for (const auto& id : simulation::BodiesOf(study)) {
        const auto shape = ShapeOfPart(study, id);
        if (!shape) {
            workspace_.Refuse(HasShape(study)        ? tr("%1.").arg(Text(shape.error))
                              : study.others.empty() ? tr("The body of this study no longer exists. Choose another one with Edit Study.")
                                                     : tr("A body of this study no longer exists. Choose the bodies again with Edit Study."));
            return std::nullopt;
        }
        if (kernel::IsMesh(shape.value)) {
            workspace_.Refuse(tr("%1 is a mesh. Convert it to a solid first.").arg(workspace_.NameOfPart(id)));
            return std::nullopt;
        }
        if (id == study.bodyId) {
            request.shape = shape.value;
        } else {
            request.others.push_back(shape.value);
        }
        request.names.push_back(workspace_.NameOfPart(id).toStdString());
        for (const auto& face : workspace_.session_.ListFaces(id)) {
            request.faceIndices[simulation::FaceKey(study, id, face.id)] = face.currentIndex;
        }
    }
    // IDs of faces that a later feature split still lead to one of the parts.
    const auto resolve = [&](const std::vector<std::string>& ids) {
        for (const auto& id : ids) {
            if (const auto index = FaceIndex(study, id)) {
                request.faceIndices[id] = *index;
            }
        }
    };
    for (const auto& s : study.supports) {
        resolve(s.faceIds);
    }
    for (const auto& l : study.loads) {
        resolve(l.faceIds);
    }
    for (const auto& l : study.localSizes) {
        resolve(l.faceIds);
    }
    return request;
}

void Simulation::ShowProgress(const QString& title, std::atomic<bool>& cancelled, const std::function<bool()>& isDone,
                              const std::function<QString()>& text, std::atomic<bool>* enough) {
    QProgressDialog progress(text(), tr("Cancel"), 0, 0, &workspace_);
    progress.setObjectName(QStringLiteral("solveProgress"));
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    progress.setMinimumWidth(360);
    connect(&progress, &QProgressDialog::canceled, this, [&cancelled]() { cancelled = true; });
    const auto* cancel = progress.findChild<QPushButton*>(QString(), Qt::FindDirectChildrenOnly);
    QPushButton* stop = nullptr;
    if (enough) {
        stop = new QPushButton(tr("Stop Here"), &progress);
        stop->setObjectName(QStringLiteral("stopHereButton"));
        stop->setToolTip(tr("Ends the calculation now and shows what was found until here"));
        connect(stop, &QPushButton::clicked, this, [enough, stop]() {
            *enough = true;
            stop->setEnabled(false);
        });
    }
    QEventLoop loop;
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&]() {
        progress.setLabelText(text());
        if (stop && cancel) { // The dialog places its own button only.
            const QSize size = stop->sizeHint().expandedTo(cancel->size());
            stop->setGeometry(QRect(QPoint(cancel->x() - size.width() - 6, cancel->y()), size));
        }
        if (isDone()) {
            loop.quit();
        }
    });
    poll.start(50);
    progress.show();
    loop.exec();
    progress.reset();
}

void Simulation::OnSolve() {
    const auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (const auto missing = simulation::MissingInput(*study); !missing.empty()) {
        workspace_.Refuse(tr("%1.").arg(Text(missing)));
        return;
    }
    auto prepared = RequestFor(*study);
    if (!prepared) {
        return;
    }
    auto& request = *prepared;

    std::atomic<bool> cancelled = false;
    std::atomic<int> stage = 0;
    std::atomic<int> done = 0; // Rounds of a flow study
    request.cancel = &cancelled;
    request.onStage = [&stage](simulation::RunStage s) { stage = static_cast<int>(s); };
    std::atomic<int> most = 0;
    request.onIteration = [&done, &most](int now, int all) {
        most = all;
        done = now;
    };
    std::atomic<int> followed = 0; // Microseconds of an impact
    request.onTime = [&followed](int now) { followed = now; };
    std::atomic<bool> enough = false;
    request.enough = &enough;
    const bool warps = study->kind == StudyKind::Warping;
    const bool hits = study->kind == StudyKind::Impact;
    const bool flows = study->kind == StudyKind::Flow;
    const bool cools = study->kind == StudyKind::Cooling;
    const QStringList stages{cools ? tr("Dividing the parts and the air into cells…") : flows ? tr("Dividing the fluid into cells…") : study->others.empty() ? tr("Dividing the body into elements…") : tr("Dividing the bodies into elements…"),
                             cools ? tr("Following the air and the heat…") : flows ? tr("OpenFOAM is calculating…") : hits ? tr("Following the impact…") : tr("CalculiX is calculating…"), tr("Reading the results…")};
    auto work = std::async(std::launch::async, [&request]() {
        auto found = simulation::RunStudy(request);
        std::vector<simulation::FlowLine> lines;
        if (found && found.value.flow) {
            lines = simulation::FlowLines(*found.value.flow, simulation::LineStarts(*found.value.flow, kFlowLines));
        }
        std::vector<simulation::AirLine> airLines;
        if (found && found.value.cooling) {
            airLines = simulation::AirLines(found.value.cooling->air, kFlowLines);
        }
        return std::tuple(std::move(found), std::move(lines), std::move(airLines));
    });
    ShowProgress(
        tr("Simulate"), cancelled, [&work]() { return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
        [&]() {
            QString text = stages.at(stage);
            if (stage == static_cast<int>(simulation::RunStage::Solving) && done > 0) {
                text += QLatin1Char('\n') + (warps ? tr("Slice %1 of %2").arg(done.load()).arg(most.load())
                                                   : tr("Round %1. It stops when the flow no longer changes.").arg(done.load()));
            }
            if (followed > 0) {
                text += QLatin1Char('\n') + tr("%1 ms so far").arg(QLocale().toString(0.001 * followed.load(), 'f', 3));
            }
            return text;
        },
        hits ? &enough : nullptr);
    auto [result, lines, airLines] = work.get();
    if (!result) {
        workspace_.Refuse(result.error.empty() ? tr("The simulation was cancelled.") : tr("%1.").arg(Text(result.error)));
        return;
    }
    results_[study->id] = {std::move(result.value), ShapesOf(*study), std::move(lines), std::move(airLines)};
    {
        const QSignalBlocker quiet(show_);
        show_->setChecked(true);
    }
    const auto nose = study->rocketId.empty() ? kernel::Result<kernel::BoundingBox>::Failure({})
                                              : workspace_.session_.GetBodyBoundingBox(study->bodyId);
    if (nose) {
        // The lines close to a slender rocket would hide it. A cut through its axis shows the air beside
        // and behind it.
        const auto region = FlowRegion(results_[study->id]);
        const double axis = 0.5 * (nose.value.min.y + nose.value.max.y);
        const QSignalBlocker quietView(flowView_);
        const QSignalBlocker quietCut(cut_);
        flowView_->setCurrentIndex(kCutAcrossY);
        cut_->setValue(static_cast<int>(std::lround(100.0 * (axis - region.min.y) / region.SizeY())));
    }
    workspace_.ClearError();
    Changed();
    const auto& solved = results_[study->id].result;
    const QString lift = solved.cooling ? CoolingMessage(*solved.cooling) : solved.warp ? tr("After the print, the bottom of the part is %1 from flat.").arg(viewport::LengthText(solved.warp->lift, workspace_.Unit(), 2)) : QString();
    if (!solved.warnings.empty()) {
        workspace_.Refuse(tr("%1.").arg(Text(solved.warnings.front())) + (lift.isEmpty() ? QString() : QLatin1Char(' ') + lift));
        return;
    }
    if (solved.warp || solved.cooling) {
        emit workspace_.StatusMessage(lift);
        return;
    }
    if (solved.impact) {
        emit workspace_.StatusMessage(tr("The highest force is %1 N, which is %2 times the weight. The parts touch for %3 ms.")
                                          .arg(Text(simulation::NumberText(solved.impact->force)), Text(simulation::NumberText(solved.impact->highestG)),
                                               Text(simulation::NumberText(solved.impact->lastsMs))));
        return;
    }
    const auto drag = simulation::DragOf(solved);
    emit workspace_.StatusMessage((flows ? tr("Solved %1 with %2 cells in %3 s.") : tr("Solved %1 with %2 elements in %3 s."))
                                      .arg(Text(study->name))
                                      .arg(solved.flow ? solved.flow->mesh.cellCount : solved.mesh.elements.size())
                                      .arg(Text(simulation::NumberText(solved.seconds))) +
                                  (drag ? QLatin1Char(' ') + tr("The drag is %1 N.").arg(Text(simulation::NumberText(drag->force))) : QString()));
}

} // namespace spark3d::ui::desktop
