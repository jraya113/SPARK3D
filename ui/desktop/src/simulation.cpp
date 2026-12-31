#include "simulation.hpp"

#include "parameter_dialog.hpp"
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
