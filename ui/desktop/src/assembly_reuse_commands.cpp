// iMates and parts whose size follows the assembly. See imates.hpp and adaptive_parts.hpp.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "constraint_names.hpp"
#include "disk_changes.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/adaptive_parts.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/imates.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using document::ConstraintKind;
using document::FeatureType;
using viewport::SelectionKind;

namespace {

constexpr double kFar = 1.0e6;
constexpr int kMostRounds = 5; // One part that changes can move the places that another one is measured from.

bool IsEdgeItem(const std::string& itemId) { return itemId.find("/edge/") != std::string::npos; }

} // namespace

viewport::SelectionInfo DesktopWorkspace::ItemOnBody(const std::string& itemId) const {
    const std::string body = document::BodyOfItem(itemId);
    const auto index = IsEdgeItem(itemId) ? session_.ResolveEdgeIndex(body, itemId) : session_.ResolveFaceIndex(body, itemId);
    if (!index) {
        return {};
    }
    return {IsEdgeItem(itemId) ? SelectionKind::Edge : SelectionKind::Face, body, itemId, *index, itemId};
}

/// The panel for iMates
class MatePanel {
public:
    MatePanel(DesktopWorkspace& workspace, std::vector<document::IMate>& all, std::vector<document::IMate>& next, QString& said)
        : workspace_(workspace), all_(all), next_(next), said_(said) {}

    void Run();

private:
    void BuildPanel();
    QString FreeName();
    assembly::ConstraintKind Kind();
    void OnInput();
    void OnWhichChosen(int index);
    void ReadAnswers();

    DesktopWorkspace& workspace_;
    std::vector<document::IMate>& all_;
    std::vector<document::IMate>& next_;
    QString& said_;
    std::optional<ParameterDialog> panel_;
    QComboBox* which_ = nullptr;
    PickField* place_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* type_ = nullptr;
    ValueBox* offset_ = nullptr;
    ValueBox* angle_ = nullptr;
    QCheckBox* flipped_ = nullptr;
    QCheckBox* removed_ = nullptr;
    std::string suggestedFor_;
};

void MatePanel::Run() {
    {
        BuildPanel();

        QObject::connect(which_, &QComboBox::currentIndexChanged, &(*panel_), [this](int index) { OnWhichChosen(index); });
        QObject::connect(&(*panel_), &ParameterDialog::ValueChanged, &(*panel_), [this]() { OnInput(); });
        QObject::connect(&(*panel_), &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_->ActiveField()); });
        panel_->SetCheck([&]() {
            ReadAnswers();
            // Nothing is written when it fails.
            const auto done = document::WriteIMates(workspace_.session_, next_);
            return done.ok ? QString() : QString::fromStdString(done.error);
        });
        name_->setText(FreeName());
        const auto before = workspace_.selection_;
        if (place_->Takes(before.kind)) {
            panel_->SetItems(place_, {before});
        } else {
            panel_->Activate(place_);
        }
        OnInput();
        const bool accepted = panel_->Run();
        workspace_.ResetPicking();
        if (!accepted) {
            return;
        }
        panel_.reset();
    }
    workspace_.Report(document::CommandResult::Success("IMates"), said_);
}

void MatePanel::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("iMate"), &workspace_);
    panel_->SetSection(ParameterDialog::Section::Input);
    which_ = panel_->AddChoice(QStringLiteral("which"), DesktopWorkspace::tr("iMate:"), {DesktopWorkspace::tr("New iMate")});
    for (const auto& mate : all_) {
        which_->addItem(QString::fromStdString(mate.name));
    }
    panel_->SetShown(which_, !all_.empty());
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("Click the face or edge that belongs against another part");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
    place_ = panel_->AddPickField(QStringLiteral("place"), DesktopWorkspace::tr("Face or edge:"), wanted);
    panel_->SetSection(ParameterDialog::Section::Behavior);
    name_ = panel_->AddText(QStringLiteral("mateName"), DesktopWorkspace::tr("Name:"), QString());
    name_->setToolTip(DesktopWorkspace::tr("Parts connect where their iMates have the same name and type"));
    type_ = panel_->AddChoice(QStringLiteral("type"), DesktopWorkspace::tr("Type:"), {});
    const auto list = [this, type = type_](const auto& kinds) {
        for (const auto& k : kinds) {
            if (document::CanBeIMate(k.kind)) {
                type->addItem(QCoreApplication::translate("DesktopWorkspace", k.label), static_cast<int>(k.kind));
            }
        }
    };
    list(kConstraints);
    list(kJoints);
    offset_ = panel_->AddLength(QStringLiteral("offset"), DesktopWorkspace::tr("Distance:"), 0.0, -kFar, kFar);
    angle_ = panel_->AddAngle(QStringLiteral("angle"), DesktopWorkspace::tr("Angle:"), 0.0, -360.0, 360.0);
    flipped_ = panel_->AddCheck(QStringLiteral("flipped"), DesktopWorkspace::tr("The other way round"), false);
    removed_ = panel_->AddCheck(QStringLiteral("removed"), DesktopWorkspace::tr("Delete this iMate"), false);
}

QString MatePanel::FreeName() {
    for (int i = 1;; ++i) {
        const auto wantedName = "iMate" + std::to_string(i);
        if (std::none_of(all_.begin(), all_.end(), [&](const auto& mate) { return mate.name == wantedName; })) {
            return QString::fromStdString(wantedName);
        }
    }
}

assembly::ConstraintKind MatePanel::Kind() {
    return static_cast<ConstraintKind>(type_->currentData().toInt());
}

void MatePanel::OnInput() {
    const bool isNew = which_->currentIndex() == 0;
    if (isNew && place_->FirstId() != suggestedFor_) {
        suggestedFor_ = place_->FirstId();
        const auto held = document::FindHeldItem(workspace_.session_, place_->BodyId(), suggestedFor_, false);
        const bool isRim = held && held.value.form == assembly::Datum::Form::Circle;
        const QSignalBlocker quiet(type_);
        type_->setCurrentIndex(type_->findData(static_cast<int>(isRim ? ConstraintKind::Insert : ConstraintKind::Mate)));
    }
    const auto k = Kind();
    panel_->SetShown(offset_, k == ConstraintKind::Mate || k == ConstraintKind::Flush || k == ConstraintKind::Insert || k == ConstraintKind::Rigid ||
                                  k == ConstraintKind::Rotational || k == ConstraintKind::Planar);
    panel_->SetShown(angle_, k == ConstraintKind::Angle || k == ConstraintKind::Rigid || k == ConstraintKind::Slider);
    panel_->SetShown(flipped_, k == ConstraintKind::Insert || k == ConstraintKind::Tangent || (assembly::IsJoint(k) && k != ConstraintKind::Ball));
    panel_->SetShown(removed_, !isNew);
}

void MatePanel::OnWhichChosen(int index) {
    const auto mate = index > 0 ? all_.at(static_cast<std::size_t>(index) - 1) : document::IMate{FreeName().toStdString()};
    name_->setText(QString::fromStdString(mate.name));
    type_->setCurrentIndex(std::max(0, type_->findData(static_cast<int>(mate.kind))));
    offset_->setValue(mate.offset);
    angle_->setValue(mate.angleDeg);
    flipped_->setChecked(mate.flipped);
    removed_->setChecked(false);
    const auto item = mate.itemId.empty() ? viewport::SelectionInfo{} : workspace_.ItemOnBody(mate.itemId);
    panel_->SetItems(place_, item.kind == SelectionKind::None ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
    OnInput();
}

void MatePanel::ReadAnswers() {
    next_ = all_;
    const auto at = static_cast<std::size_t>(std::max(0, which_->currentIndex() - 1));
    const bool isNew = which_->currentIndex() == 0;
    if (!isNew && removed_->isChecked()) {
        next_.erase(next_.begin() + static_cast<std::ptrdiff_t>(at));
        said_ = DesktopWorkspace::tr("Deleted the iMate %1.").arg(which_->currentText());
        return;
    }
    document::IMate mate{name_->text().trimmed().toStdString(), Kind(), place_->FirstId()};
    mate.offset = offset_->isVisibleTo(&(*panel_)) ? offset_->value() : 0.0;
    mate.angleDeg = angle_->isVisibleTo(&(*panel_)) ? angle_->value() : 0.0;
    mate.flipped = flipped_->isVisibleTo(&(*panel_)) && flipped_->isChecked();
    said_ = DesktopWorkspace::tr("The iMate %1 connects this part wherever another part has one with this name.")
                .arg(QString::fromStdString(mate.name));
    isNew ? next_.push_back(std::move(mate)) : void(next_.at(at) = std::move(mate));
}

void DesktopWorkspace::OnIMate() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("An iMate sits on a face or an edge. Make the part first."));
        return;
    }
    auto all = document::ReadIMates(session_);
    std::vector<document::IMate> next;
    QString said;
    MatePanel(*this, all, next, said).Run();
}

void DesktopWorkspace::ConnectIMates(const std::string& bodyId) {
    const auto done = document::ConnectIMates(session_, bodyId);
    if (done.empty()) {
        if (bodyId.empty()) {
            ClearError();
            emit StatusMessage(tr("No two parts have free iMates with the same name and type."));
        }
        return;
    }
    QStringList names;
    for (const auto& name : done) {
        names << QString::fromStdString(name);
    }
    Report(document::CommandResult::Success("IMates"), tr("Connected by iMates: %1.").arg(names.join(QStringLiteral(", "))));
}

void DesktopWorkspace::OnConnectIMates() {
    if (!HasComponents()) {
        Refuse(tr("Place a part first."));
        return;
    }
    ConnectIMates({});
}

/// The panel for parts that take their size from others
class SizeAdapting {
public:
    explicit SizeAdapting(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    struct Part {
        std::string id;
        std::string bodyId;
        QString name;
    };

    void BuildPanel();
    void ListParameters();
    bool IsDistance();
    document::AdaptiveSize ReadAnswers();
    void OnInput();
    void OnWhichChosen(int index);

    DesktopWorkspace& workspace_;
    std::vector<Part> parts_;
    std::vector<document::AdaptiveSize> all_;
    std::optional<document::FeatureNode> chosen_;
    std::optional<ParameterDialog> panel_;
    QComboBox* which_ = nullptr;
    QComboBox* part_ = nullptr;
    QComboBox* parameter_ = nullptr;
    QComboBox* measure_ = nullptr;
    PickField* first_ = nullptr;
    PickField* second_ = nullptr;
    ValueBox* added_ = nullptr;
    QCheckBox* removed_ = nullptr;
    QLabel* note_ = nullptr;
};

void SizeAdapting::Run() {
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (f.type == FeatureType::Component && document::IsActive(f) && f.component && !f.component->parameters.empty()) {
            parts_.push_back({f.id, f.outputBodyId, QString::fromStdString(f.name)});
        }
    }
    if (parts_.empty()) {
        workspace_.Refuse(
            workspace_.HasComponents()
                ? DesktopWorkspace::tr("No part here has parameters. Give the size a name in the part first, under Parameters.")
                : DesktopWorkspace::tr("Place a part first."));
        return;
    }
    all_ = document::ReadAdaptiveSizes(workspace_.session_);
    chosen_ = workspace_.SelectedComponent();
    std::vector<document::AdaptiveSize> next;
    std::string agreed; // The panel says that this file changes.
    {
        BuildPanel();

        QObject::connect(part_, &QComboBox::currentIndexChanged, &(*panel_), [&]() {
            ListParameters();
            OnInput();
        });
        QObject::connect(which_, &QComboBox::currentIndexChanged, &(*panel_), [this](int index) { OnWhichChosen(index); });
        QObject::connect(&(*panel_), &ParameterDialog::ValueChanged, &(*panel_), [this]() { OnInput(); });
        QObject::connect(&(*panel_), &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_->ActiveField()); });
        panel_->SetCheck([&]() {
            next = all_;
            const auto at = static_cast<std::size_t>(std::max(0, which_->currentIndex() - 1));
            if (which_->currentIndex() == 0) {
                next.push_back(ReadAnswers());
            } else if (removed_->isChecked()) {
                next.erase(next.begin() + static_cast<std::ptrdiff_t>(at));
            } else {
                next.at(at) = ReadAnswers();
            }
            const auto done = document::WriteAdaptiveSizes(workspace_.session_, next);
            return done.ok ? QString() : QString::fromStdString(done.error);
        });
        ListParameters();
        panel_->Activate(first_);
        OnInput();
        const bool accepted = panel_->Run();
        workspace_.ResetPicking();
        if (!accepted) {
            return;
        }
        if (const auto f = workspace_.session_.GetFeature(ReadAnswers().componentId); f && !removed_->isChecked()) {
            agreed = f->componentFile;
        }
        panel_.reset();
    }
    const auto adapted = workspace_.AdaptParts(agreed);
    if (!adapted.problem.isEmpty()) {
        emit workspace_.DocumentMutated();
        workspace_.Refuse(adapted.problem);
        return;
    }
    workspace_.Report(
        document::CommandResult::Success("Adaptive"),
        adapted.declined && adapted.files.isEmpty() ? DesktopWorkspace::tr("The files of the parts stay as they are.")
        : adapted.files.isEmpty()                   ? DesktopWorkspace::tr("The part fits. Update Parts checks it again.")
                                                    : DesktopWorkspace::tr("Changed %1 to fit.").arg(adapted.files.join(QStringLiteral(", "))));
}

void SizeAdapting::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("Adapt Size"), &workspace_);
    panel_->SetSection(ParameterDialog::Section::Input);
    which_ = panel_->AddChoice(QStringLiteral("which"), DesktopWorkspace::tr("Size:"), {DesktopWorkspace::tr("New size")});
    for (const auto& size : all_) {
        const auto found = std::find_if(parts_.begin(), parts_.end(), [&](const auto& part) { return part.id == size.componentId; });
        which_->addItem((found == parts_.end() ? DesktopWorkspace::tr("(gone)") : found->name) + QStringLiteral(" · ") +
                        QString::fromStdString(size.parameter));
    }
    panel_->SetShown(which_, !all_.empty());
    part_ = panel_->AddChoice(QStringLiteral("part"), DesktopWorkspace::tr("Part that changes:"), {});
    for (const auto& each : parts_) {
        part_->addItem(each.name, QString::fromStdString(each.id));
    }
    if (chosen_) {
        part_->setCurrentIndex(std::max(0, part_->findData(QString::fromStdString(chosen_->id))));
    }
    parameter_ = panel_->AddChoice(QStringLiteral("parameter"), DesktopWorkspace::tr("Its parameter:"), {});
    measure_ = panel_->AddChoice(QStringLiteral("measure"), DesktopWorkspace::tr("Follows:"),
                                 {DesktopWorkspace::tr("A distance"), DesktopWorkspace::tr("A diameter")});
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("Click a face or an edge of another part");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
    first_ = panel_->AddPickField(QStringLiteral("first"), DesktopWorkspace::tr("From:"), wanted);
    wanted.request = DesktopWorkspace::tr("Click the face or edge to measure to");
    second_ = panel_->AddPickField(QStringLiteral("second"), DesktopWorkspace::tr("To:"), wanted);
    panel_->SetSection(ParameterDialog::Section::Behavior);
    added_ = panel_->AddLength(QStringLiteral("added"), DesktopWorkspace::tr("Add to it:"), 0.0, -kFar, kFar);
    added_->setToolTip(DesktopWorkspace::tr("Such as a play. Below 0 makes the part smaller"));
    removed_ = panel_->AddCheck(QStringLiteral("removed"), DesktopWorkspace::tr("Stop following"), false);
    note_ = panel_->AddNote(QStringLiteral("facts"));
}

void SizeAdapting::ListParameters() {
    const auto f = workspace_.session_.GetFeature(part_->currentData().toString().toStdString());
    const auto before = parameter_->currentText();
    const QSignalBlocker quiet(parameter_);
    parameter_->clear();
    if (f && f->component) {
        for (const auto& [parameterName, value] : f->component->parameters) {
            parameter_->addItem(QString::fromStdString(parameterName));
        }
    }
    parameter_->setCurrentIndex(std::max(0, parameter_->findText(before)));
}

bool SizeAdapting::IsDistance() {
    return measure_->currentIndex() == static_cast<int>(document::AdaptiveMeasure::Distance);
}

document::AdaptiveSize SizeAdapting::ReadAnswers() {
    return document::AdaptiveSize{part_->currentData().toString().toStdString(), parameter_->currentText().toStdString(),
                                  static_cast<document::AdaptiveMeasure>(measure_->currentIndex()), first_->FirstId(),
                                  IsDistance() ? second_->FirstId() : std::string(), added_->value()};
}

void SizeAdapting::OnInput() {
    panel_->SetShown(second_->button, IsDistance());
    panel_->SetLabel(first_->button, IsDistance() ? DesktopWorkspace::tr("From:") : DesktopWorkspace::tr("Round face:"));
    panel_->SetShown(removed_, which_->currentIndex() > 0);
    const auto size = ReadAnswers();
    const auto f = workspace_.session_.GetFeature(size.componentId);
    const auto now = f && f->component ? f->component->parameters.find(size.parameter) : std::map<std::string, double>::const_iterator{};
    if (!panel_->IsComplete() || !f || !f->component || now == f->component->parameters.end()) {
        panel_->SetShown(note_, false);
        return;
    }
    const auto will = document::MeasureFor(workspace_.session_, size);
    note_->setText(will ? DesktopWorkspace::tr("%1 is %2 now and becomes %3. This changes the file of the part.")
                              .arg(QString::fromStdString(size.parameter), viewport::LengthText(now->second, panel_->Unit()),
                                   viewport::LengthText(will.value, panel_->Unit()))
                        : QString::fromStdString(will.error));
    panel_->SetShown(note_, true);
}

void SizeAdapting::OnWhichChosen(int index) {
    const auto size = index > 0 ? all_.at(static_cast<std::size_t>(index) - 1) : document::AdaptiveSize{};
    if (index > 0) {
        part_->setCurrentIndex(part_->findData(QString::fromStdString(size.componentId)));
        parameter_->setCurrentIndex(parameter_->findText(QString::fromStdString(size.parameter)));
    }
    measure_->setCurrentIndex(static_cast<int>(size.measure));
    added_->setValue(size.added);
    removed_->setChecked(false);
    for (const auto& [field, id] : {std::pair{first_, size.firstItem}, {second_, size.secondItem}}) {
        const auto item = id.empty() ? viewport::SelectionInfo{} : workspace_.ItemOnBody(id);
        panel_->SetItems(field, item.kind == SelectionKind::None ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
    }
    OnInput();
}

void DesktopWorkspace::OnAdaptSize() {
    SizeAdapting(*this).Run();
}

bool DesktopWorkspace::MayAdapt(const std::vector<std::string>& files) {
    constexpr std::size_t kMostNames = 12;
    QStringList names;
    for (const auto& file : files) {
        names << QDir::toNativeSeparators(QString::fromStdString(file));
    }
    QMessageBox box(QMessageBox::Question, tr("Change Part Files"),
                    files.size() == 1 ? tr("This part no longer fits, so its file has to change:") : tr("These %1 parts no longer fit, so their files have to change:").arg(files.size()),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setObjectName(QStringLiteral("adaptQuestion"));
    box.setTextFormat(Qt::PlainText);
    QString list = names.mid(0, kMostNames).join(QLatin1Char('\n'));
    if (files.size() > kMostNames) {
        list += QLatin1Char('\n') + tr("and %1 more, see the details").arg(files.size() - kMostNames);
        box.setDetailedText(names.join(QLatin1Char('\n')));
    }
    box.setInformativeText(list + QStringLiteral("\n\n") + tr("Other assemblies with the same parts change too. Undo does not bring the old sizes back. Go ahead?"));
    box.setDefaultButton(QMessageBox::No);
    return box.exec() == QMessageBox::Yes;
}

DesktopWorkspace::Adapted DesktopWorkspace::AdaptParts(const std::string& agreed) {
    Adapted out;
    std::set<std::string> allowed{agreed};
    for (int round = 0; round < kMostRounds; ++round) {
        const auto changes = document::ChangesToAdapt(session_);
        if (changes.empty()) {
            return out;
        }
        std::vector<std::string> asked;
        for (const auto& change : changes) {
            const QString file = QString::fromStdString(change.file);
            if (DocumentAt(file)) {
                out.problem = tr("%1 has to change to fit, but it is open. Save and close it, then click Update Parts.").arg(QFileInfo(file).completeBaseName());
                return out;
            }
            if (!allowed.contains(change.file)) {
                asked.push_back(change.file);
            }
        }
        // One part can move another, so a later round can come to files that were not asked for yet.
        if (!asked.empty() && !MayAdapt(asked)) {
            out.declined = true;
            return out;
        }
        allowed.insert(asked.begin(), asked.end());
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        for (const auto& change : changes) {
            const QString name = QFileInfo(QString::fromStdString(change.file)).completeBaseName();
            const OwnWrite own(QString::fromStdString(change.file));
            if (const auto done = document::AdaptFile(change, components_); !done) {
                out.problem = tr("%1 could not change to fit: %2").arg(name, QString::fromStdString(done.error));
                break;
            }
            if (!out.files.contains(name)) {
                out.files << name;
            }
        }
        // Also what was changed before a problem
        const auto loaded = session_.ReloadComponents(components_);
        QGuiApplication::restoreOverrideCursor();
        if (!loaded.ok && out.problem.isEmpty()) {
            out.problem = QString::fromStdString(loaded.error);
        }
        if (!out.problem.isEmpty()) {
            return out;
        }
    }
    if (!document::ChangesToAdapt(session_).empty()) {
        out.problem = tr("The sizes that follow each other do not come to rest. Look at them under Adapt Size.");
    }
    return out;
}

} // namespace spark3d::ui::desktop
