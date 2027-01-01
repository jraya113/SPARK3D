// The Motion tab: the studies of the document. What it saves to files is in motion_files.cpp.
#include "motion_controller.hpp"

#include "background_work.hpp"
#include "constraint_names.hpp"
#include "motion_graph.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QDockWidget>
#include <QTabWidget>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using motion::Driver;
using motion::MotionBook;
using motion::MotionStudy;
using Kind = MotionRow::Kind;

namespace {

Driver* DriverIn(MotionStudy& study, int id) {
    const auto found = std::find_if(study.drivers.begin(), study.drivers.end(), [&](const auto& d) { return d.id == id; });
    return found == study.drivers.end() ? nullptr : &*found;
}

} // namespace

MotionController::MotionController(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("motionController"));
    BuildTab();
    BuildPanel();
    connect(workspace_.ribbon_, &QTabWidget::currentChanged, this, &MotionController::ShowPanel);
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, &MotionController::Refresh);
}

MotionController::~MotionController() = default;

MotionController* MotionController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<MotionController*>(QStringLiteral("motionController"), Qt::FindDirectChildrenOnly);
}

void MotionController::BuildTab() {
    const auto large = [this](const char* name, const QString& text, const char* command, const QString& tip) -> QWidget* {
        return MakeLargeButton(&workspace_, workspace_.CommandItem(name, text, command, tip));
    };
    index_ = workspace_.ribbon_->addTab(
        MakeRibbonTab(
            workspace_.ribbon_,
            {{tr("Study"),
              {large("motionStudyButton", tr("New\nStudy"), "motion.study", tr("Lets the parts of the assembly move for a while, and shows what forces that takes")),
               large("motionSettingsButton", tr("Study\nSettings"), "motion.settings", tr("Duration, gravity, floor and whether parts stop each other"))}},
             {tr("Motors and Loads"),
              {large("motionMotorButton", tr("Motor"), "motion.motor", tr("Turns or slides a joint")),
               large("motionSpringButton", tr("Spring"), "motion.spring", tr("Pulls two parts together or pushes them apart, with or without a damper")),
               large("motionForceButton", tr("Force"), "motion.force", tr("Pushes on a face or an edge"))}},
             {tr("Simulation Player"),
              {large("motionRunButton", tr("Run"), "motion.run", tr("Works out the motion of the study and plays it")),
               large("motionKeepButton", tr("Keep\nPosition"), "motion.keep", tr("Leaves the parts where the player shows them now")),
               large("motionVideoButton", tr("Save\nVideo"), "motion.video", tr("Saves the motion as a video or as numbered pictures"))},
              true},
             {tr("Results"),
              {large("motionGraphButton", tr("Output\nGrapher"), "motion.graph", tr("Draws speeds, joint loads and the torque of motors over time")),
               large("motionTableButton", tr("Save\nTable"), "motion.table", tr("Saves all values over time for a spreadsheet"))}}}),
        DesktopWorkspace::tr("Motion"));
}

void MotionController::BuildPanel() {
    const auto dock = [this](const QString& title, const char* name, Qt::DockWidgetArea area, QWidget* content) {
        auto* made = new QDockWidget(title, &workspace_);
        made->setObjectName(QString::fromLatin1(name));
        made->setWidget(content);
        workspace_.addDockWidget(area, made);
        made->hide();
        return made;
    };
    panel_ = new MotionPanel(&workspace_);
    dock_ = dock(DesktopWorkspace::tr("Motion"), "motionDock", Qt::RightDockWidgetArea, panel_);
    graph_ = new MotionGraph(&workspace_);
    graphDock_ = dock(tr("Output Grapher"), "motionGraphDock", Qt::BottomDockWidgetArea, graph_);
    // Each of these can open a panel, so an open one closes first, as for the buttons of the ribbon.
    const auto later = [this](auto method) {
        return [this, method](const MotionRow& row, auto... more) {
            ParameterDialog::RunCommand(this, [this, method, row, more...]() { (this->*method)(row, more...); });
        };
    };
    connect(panel_, &MotionPanel::EditWanted, this, later(&MotionController::Edit));
    connect(panel_, &MotionPanel::DeleteWanted, this, later(&MotionController::Delete));
    connect(panel_, &MotionPanel::CopyWanted, this, later(&MotionController::Copy));
    connect(panel_, &MotionPanel::ActiveChanged, this, later(&MotionController::SetActive));
    connect(panel_, &MotionPanel::Selected, this, [this]() {
        ShowOutcome();
        MarkDriver();
    });
    connect(panel_, &MotionPanel::MomentShown, this, &MotionController::ShowMoment);
    connect(graph_, &MotionGraph::MomentPicked, panel_, &MotionPanel::GoTo);
}

void MotionController::ShowPanel() {
    const bool isOpen = workspace_.ribbon_->currentIndex() == index_;
    dock_->setVisible(isOpen);
    if (isOpen) {
        Refresh();
        return;
    }
    graphDock_->hide();
    Rest();
    if (workspace_.viewport_) {
        workspace_.viewport_->SetGuides({});
    }
}

void MotionController::Refresh() {
    if (last_ && last_->contents != workspace_.session_.ContentId()) {
        Rest();
        last_.reset();
    }
    if (workspace_.ribbon_->currentIndex() == index_) {
        panel_->Show(Book(), Joints());
        ShowOutcome();
        MarkDriver();
    }
}

void MotionController::Rest() {
    panel_->Stop();
    if (!std::exchange(shown_, {}).empty()) {
        workspace_.ShowPlaces({});
    }
}

bool MotionController::HasStudies() const { return !workspace_.session_.Record(motion::kMotionRecord).empty(); }

MotionBook MotionController::Book() const {
    const auto read = motion::BookFromJson(workspace_.session_.Record(motion::kMotionRecord));
    return read ? read.value : MotionBook{};
}

bool MotionController::Store(const MotionBook& book, const QString& message) {
    return workspace_.Report(workspace_.session_.SetRecord(motion::kMotionRecord, motion::ToJson(book)), message);
}

std::vector<MotionPanel::Joint> MotionController::Joints() const {
    std::vector<MotionPanel::Joint> out;
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (f.type == document::FeatureType::Constraint && !f.suppressed && !f.rolledBack) {
            out.push_back({f.id, QString::fromStdString(f.name)});
        }
    }
    return out;
}

MotionForms MotionController::Forms() {
    std::string joint;
    if (const auto f = workspace_.session_.GetFeature(workspace_.selectedFeature_); f && f->type == document::FeatureType::Constraint) {
        joint = f->id;
    }
    if (const auto row = panel_->Current(); row.kind == Kind::Joint) {
        joint = row.joint;
    }
    return MotionForms({workspace_, workspace_.session_, workspace_.FormulaEvaluator(),
                        [this](ParameterDialog& panel) {
                            connect(&panel, &ParameterDialog::FieldActivated, &workspace_, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
                        },
                        [this]() { workspace_.ResetPicking(); }, workspace_.selectedItems_, std::move(joint)});
}

void MotionController::Run(const std::string& id) {
    if (id != "motion.keep" && id != "motion.graph") { // These two are about what the player shows.
        workspace_.FinishTools();
        Rest();
    }
    if (const auto read = motion::BookFromJson(workspace_.session_.Record(motion::kMotionRecord)); !read) {
        workspace_.Refuse(QString::fromStdString(read.error));
        return;
    }
    if (workspace_.ribbon_->currentIndex() != index_) {
        workspace_.GoToTab(index_);
    }
    if (id == "motion.study") {
        AddStudy();
    } else if (id == "motion.settings") {
        const auto row = panel_->Current();
        Edit({row.kind == Kind::None ? Kind::None : Kind::Study, row.study, 0, {}});
    } else if (id == "motion.motor") {
        AddDriver(Driver::Kind::Motor);
    } else if (id == "motion.spring") {
        AddDriver(Driver::Kind::Spring);
    } else if (id == "motion.force") {
        AddDriver(Driver::Kind::Force);
    } else if (id == "motion.run") {
        if (Compute()) {
            ShowOutcome();
            panel_->Play();
        }
    } else if (id == "motion.keep") {
        KeepPosition();
    } else if (id == "motion.video") {
        SaveVideo();
    } else if (id == "motion.graph") {
        if (graphDock_->isVisible()) {
            graphDock_->hide();
        } else if (Compute()) {
            ShowOutcome();
            graphDock_->show();
        }
    } else if (id == "motion.table") {
        SaveTable();
    }
}

MotionStudy* MotionController::Chosen(MotionBook& book) {
    if (panel_->Current().kind == Kind::None) {
        Refresh();
    }
    const auto row = panel_->Current();
    const auto found = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == row.study; });
    if (found == book.studies.end()) {
        workspace_.Refuse(tr("Add a motion study first, with New Study."));
        return nullptr;
    }
    return &*found;
}

void MotionController::AddStudy() {
    if (!workspace_.HasComponents()) {
        workspace_.Refuse(tr("A motion study needs an assembly. Place parts and connect them with joints first."));
        return;
    }
    auto book = Book();
    auto study = motion::NewStudy(book, workspace_.session_);
    if (Forms().Ask(study)) {
        const MotionRow row{Kind::Study, study.id, 0, {}};
        book.studies.push_back(std::move(study));
        if (Store(book, tr("Added a motion study. Add motors, springs or forces, then choose Run."))) {
            panel_->Select(row);
        }
    }
}

void MotionController::AddDriver(Driver::Kind kind) {
    auto book = Book();
    auto* study = Chosen(book);
    if (!study) {
        return;
    }
    if (kind == Driver::Kind::Motor) {
        const auto features = workspace_.session_.ListFeatures();
        const bool hasJoint = std::any_of(features.begin(), features.end(), [](const auto& f) {
            return f.type == document::FeatureType::Constraint && !f.suppressed && assembly::IsJoint(KindOf(f)) &&
                   (assembly::CanTurn(KindOf(f)) || assembly::CanSlide(KindOf(f)));
        });
        if (!hasJoint) {
            workspace_.Refuse(tr("A motor needs a joint that turns or slides. Add one with Joint on the Assemble tab."));
            return;
        }
    }
    Driver driver;
    driver.kind = kind;
    driver.value = kind == Driver::Kind::Force ? 10.0 : driver.value;
    motion::NameDriver(*study, driver);
    if (Forms().Ask(driver)) {
        const MotionRow row{Kind::Driver, study->id, driver.id, {}};
        const QString name = QString::fromStdString(driver.name);
        study->drivers.push_back(std::move(driver));
        if (Store(book, tr("Added %1 to the study.").arg(name))) {
            panel_->Select(row);
        }
    }
}

void MotionController::Edit(const MotionRow& row) {
    Rest();
    auto book = Book();
    auto* study = Chosen(book);
    if (!study) {
        return;
    }
    if (row.kind == Kind::Study) {
        if (Forms().Ask(*study)) {
            Store(book, tr("Changed the study."));
        }
    } else if (auto* driver = row.kind == Kind::Driver ? DriverIn(*study, row.driver) : nullptr; driver && Forms().Ask(*driver)) {
        Store(book, tr("Changed %1.").arg(QString::fromStdString(driver->name)));
    }
}

void MotionController::Delete(const MotionRow& row) {
    auto book = Book();
    if (row.kind == Kind::Study) {
        std::erase_if(book.studies, [&](const auto& s) { return s.id == row.study; });
        Store(book, tr("Deleted the study."));
    } else if (auto* study = row.kind == Kind::Driver ? Chosen(book) : nullptr) {
        std::erase_if(study->drivers, [&](const auto& d) { return d.id == row.driver; });
        Store(book, tr("Deleted it from the study."));
    }
}

void MotionController::Copy(const MotionRow& row) {
    auto book = Book();
    const auto found = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == row.study; });
    if (found == book.studies.end()) {
        return;
    }
    auto copy = *found;
    const auto fresh = motion::NewStudy(book, workspace_.session_);
    copy.id = fresh.id;
    copy.name = fresh.name;
    book.studies.push_back(std::move(copy));
    if (Store(book, tr("Copied the study."))) {
        panel_->Select({Kind::Study, fresh.id, 0, {}});
    }
}

void MotionController::SetActive(const MotionRow& row, bool isActive) {
    auto book = Book();
    const auto study = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == row.study; });
    if (study == book.studies.end()) {
        return;
    }
    if (row.kind == Kind::Joint) {
        std::erase(study->released, row.joint);
        if (!isActive) {
            study->released.push_back(row.joint);
        }
        Store(book, isActive ? tr("It holds during the motion.") : tr("It only says where the parts are at the beginning."));
    } else if (auto* driver = DriverIn(*study, row.driver); driver && driver->active != isActive) {
        driver->active = isActive;
        Store(book, isActive ? tr("%1 works again.").arg(QString::fromStdString(driver->name))
                             : tr("The study leaves %1 out.").arg(QString::fromStdString(driver->name)));
    }
}

const MotionController::Outcome* MotionController::ResultOf(int study) const {
    return last_ && last_->study.id == study && last_->contents == workspace_.session_.ContentId() ? last_.get() : nullptr;
}

const MotionController::Outcome* MotionController::Compute() {
    auto book = Book();
    const auto* study = Chosen(book);
    if (!study) {
        return nullptr;
    }
    if (const auto* known = ResultOf(study->id)) {
        return known;
    }
    auto scene = motion::SceneOf(workspace_.session_, *study, [this](const std::string& body) { return workspace_.MaterialOfBody(body).density; });
    if (!scene) {
        panel_->ShowAnswer(QString::fromStdString(scene.error), true);
        workspace_.Refuse(QString::fromStdString(scene.error));
        return nullptr;
    }
    auto result = kernel::Result<motion::MotionResult>::Failure({});
    const bool isDone = RunInBackground(&workspace_, tr("Run"), tr("Working out how the parts move…"), QStringLiteral("motionProgress"),
                                        [&](const std::atomic<bool>& canceled) {
                                            result = motion::RunMotion(std::move(scene.value), study->seconds, [&](double) { return !canceled; });
                                        });
    if (!isDone) {
        return nullptr;
    }
    if (!result) {
        panel_->ShowAnswer(QString::fromStdString(result.error), true);
        workspace_.Refuse(QString::fromStdString(result.error));
        return nullptr;
    }
    auto curves = motion::CurvesOf(result.value);
    last_ = std::make_unique<const Outcome>(Outcome{workspace_.session_.ContentId(), *study, std::move(result.value), std::move(curves)});
    return last_.get();
}

void MotionController::ShowOutcome() {
    const auto book = Book();
    const auto row = panel_->Current();
    const auto study = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == row.study; });
    if (study == book.studies.end()) {
        panel_->ShowSteps({});
        panel_->ShowAnswer({}, false);
        panel_->SetLength(0.0);
        graph_->Show(nullptr, nullptr);
        return;
    }
    const auto* outcome = ResultOf(study->id);
    const auto features = workspace_.session_.ListFeatures();
    const bool hasGround = std::any_of(features.begin(), features.end(), [](const auto& f) {
        const auto grounded = f.parameters.find(document::param::kGrounded);
        return f.type == document::FeatureType::Component && grounded != f.parameters.end() && grounded->second != 0.0;
    });
    panel_->ShowSteps({{!Joints().empty(), tr("Connect the parts with joints")},
                       {hasGround || study->hasFloor, tr("Ground a part, or turn the floor on")},
                       {study->hasGravity || !study->drivers.empty(), tr("Add a motor, a spring or a force, or use gravity")},
                       {outcome != nullptr, tr("Run the study")}});
    if (!outcome) {
        panel_->ShowAnswer({}, false);
        panel_->SetLength(0.0);
        graph_->Show(nullptr, nullptr);
        return;
    }
    QStringList lines;
    for (const auto& line : motion::InWords(outcome->result)) {
        lines << QString::fromStdString(line);
    }
    for (const auto& note : outcome->result.model.notes) {
        lines << tr("Note: %1.").arg(QString::fromStdString(note));
    }
    panel_->ShowAnswer(lines.join(QLatin1Char('\n')), false);
    if (panel_->Now() == 0.0) {
        panel_->SetLength(outcome->result.moments.back().seconds);
    }
    graph_->Show(&outcome->result, &outcome->curves);
}

void MotionController::ShowMoment(double seconds) {
    const auto* outcome = ResultOf(panel_->Current().study);
    if (!outcome) {
        return;
    }
    shown_ = seconds > 0.0 ? outcome->result.model.PlacesAt(outcome->result.At(seconds)) : std::vector<document::ComponentPlace>{};
    workspace_.ShowPlaces(shown_);
    graph_->SetMoment(seconds);
}

void MotionController::MarkDriver() {
    if (!workspace_.viewport_) {
        return;
    }
    viewport::Guides guides;
    const auto row = panel_->Current();
    auto book = Book();
    const auto study = std::find_if(book.studies.begin(), book.studies.end(), [&](const auto& s) { return s.id == row.study; });
    if (const auto* driver = row.kind == Kind::Driver && study != book.studies.end() ? DriverIn(*study, row.driver) : nullptr;
        driver && driver->kind != Driver::Kind::Motor) {
        const auto place = [&](const std::string& body, const std::string& item) {
            return body.empty() ? std::optional(assembly::Datum{assembly::Datum::Form::Point, driver->place})
                                : [&]() { auto found = document::FindHeldItem(workspace_.session_, body, item, false);
                                          return found ? std::optional(found.value) : std::nullopt; }();
        };
        const auto at = place(driver->bodyId, driver->itemId);
        const auto other = driver->kind == Driver::Kind::Spring ? place(driver->otherBodyId, driver->otherItemId) : std::nullopt;
        if (at && driver->kind == Driver::Kind::Force) {
            auto way = driver->alongFace ? kernel::Vec3{-at->direction.x, -at->direction.y, -at->direction.z} : driver->direction;
            const double by = driver->flipped != (driver->value < 0.0) ? 30.0 : -30.0; // From where it pushes
            guides.chosenPoints.push_back(at->point);
            guides.chosenLines.push_back({{at->point.x + by * way.x, at->point.y + by * way.y, at->point.z + by * way.z}, at->point});
        } else if (at && other) {
            guides.chosenPoints = {at->point, other->point};
            guides.chosenLines.push_back({at->point, other->point});
        }
    }
    workspace_.viewport_->SetGuides(guides);
}

void MotionController::KeepPosition() {
    if (shown_.empty()) {
        workspace_.Refuse(tr("Run the study and stop the player where the parts should stay."));
        return;
    }
    const auto places = std::exchange(shown_, {});
    if (!workspace_.Report(workspace_.session_.SetComponentPlaces(places), tr("The parts stay where the motion has brought them."))) {
        workspace_.ShowPlaces({});
    }
}

} // namespace spark3d::ui::desktop
