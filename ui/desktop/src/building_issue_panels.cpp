// The Building tab: issues, which other programs read as BCF files, and requirements from IDS files
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_table.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "spark3d/bim_engines/issue_files.hpp"
#include "spark3d/bim_engines/requirements.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QBuffer>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;
constexpr double kMillimeters = 1000.0; // In a meter
constexpr int kMostRows = 1000;         // Of one requirement
constexpr const char* kNameSetting = "building/issueAuthor";

QString TextFrom(const std::string& text) {
    return QString::fromStdString(text);
}

bim::IssueView ViewFrom(const viewport::CameraState& camera) {
    bim::IssueView view;
    const auto& eye = camera.position;
    view.eye = {eye[0] / kMillimeters, eye[1] / kMillimeters, eye[2] / kMillimeters};
    const double x = camera.focalPoint[0] - eye[0];
    const double y = camera.focalPoint[1] - eye[1];
    const double z = camera.focalPoint[2] - eye[2];
    if (const double length = std::hypot(x, y, z); length > 0.0) {
        view.direction = {x / length, y / length, z / length};
    }
    view.up = {camera.viewUp[0], camera.viewUp[1], camera.viewUp[2]};
    view.angle = camera.viewAngle;
    if (camera.parallelProjection) {
        view.height = 2.0 * camera.parallelScale / kMillimeters;
    }
    return view;
}

viewport::CameraState CameraFrom(const bim::IssueView& view) {
    constexpr double kAhead = 10.0 * kMillimeters; // The point that the view turns around
    viewport::CameraState camera;
    camera.position = {view.eye.x * kMillimeters, view.eye.y * kMillimeters, view.eye.z * kMillimeters};
    camera.focalPoint = {camera.position[0] + view.direction.x * kAhead, camera.position[1] + view.direction.y * kAhead, camera.position[2] + view.direction.z * kAhead};
    camera.viewUp = {view.up.x, view.up.y, view.up.z};
    camera.viewAngle = std::clamp(view.angle, 1.0, 170.0);
    camera.parallelProjection = view.height.has_value();
    camera.parallelScale = view.height ? *view.height * kMillimeters / 2.0 : camera.parallelScale;
    return camera;
}

std::string PictureOf(viewport::ViewportWidget& view) {
    constexpr int kWidth = 800; // Enough to know the place again
    const QImage whole = view.Picture();
    QByteArray bytes;
    QBuffer file(&bytes);
    file.open(QIODevice::WriteOnly);
    if (whole.isNull() || !(whole.width() > kWidth ? whole.scaledToWidth(kWidth, Qt::SmoothTransformation) : whole).save(&file, "PNG")) {
        return {};
    }
    return bytes.toStdString();
}

/// A choice that also takes another text, because each project has words of its own
QComboBox* AddWords(ParameterDialog& panel, const QString& name, const QString& label, const QStringList& usual, const std::string& now) {
    auto* choice = panel.AddChoice(name, label, usual);
    choice->setEditable(true);
    choice->setCurrentText(TextFrom(now));
    return choice;
}

QString CommentsOf(const bim::BuildingIssue& issue) {
    QStringList lines;
    for (const auto& comment : issue.comments) {
        const QString who = TextFrom(comment.author);
        lines << TextFrom(comment.date).left(10) + (who.isEmpty() ? QString() : QStringLiteral(", ") + who) + QStringLiteral(": ") + TextFrom(comment.text);
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

std::vector<bim::BuildingIssue> BuildingController::Issues() const {
    return bim::ReadIssues(workspace_.session_.Record(bim::kIssuesRecord));
}

bool BuildingController::StoreIssues(const std::vector<bim::BuildingIssue>& issues, const QString& message) {
    return workspace_.Report(workspace_.session_.SetRecord(bim::kIssuesRecord, bim::WriteIssues(issues)), message);
}

bim::BuildingIssue BuildingController::NewIssue(const QString& title, const std::string& kind, std::vector<std::string> parts) const {
    bim::BuildingIssue issue;
    issue.id = bim::NewIssueId();
    issue.title = title.toStdString();
    issue.kind = kind;
    issue.date = bim::IssueDate();
    issue.author = Settings().value(QLatin1String(kNameSetting)).toString().toStdString();
    issue.parts = std::move(parts);
    if (workspace_.viewport_) {
        issue.view = ViewFrom(workspace_.viewport_->CaptureCameraState());
        issue.picture = PictureOf(*workspace_.viewport_);
    }
    return issue;
}

bool BuildingController::AskIssue(bim::BuildingIssue& issue) {
    ParameterDialog panel(tr("Issue"), ParameterDialog::HostOr(&workspace_));
    auto* title = panel.AddText(QStringLiteral("issueTitle"), tr("Title:"), TextFrom(issue.title));
    auto* text = panel.AddLines(QStringLiteral("issueText"), tr("Description:"), TextFrom(issue.description));
    auto* kind = AddWords(panel, QStringLiteral("issueKind"), tr("Kind:"), {QStringLiteral("Clash"), QStringLiteral("Request"), QStringLiteral("Remark"), QStringLiteral("Error")}, issue.kind);
    auto* status = AddWords(panel, QStringLiteral("issueStatus"), tr("Status:"), {QStringLiteral("Open"), QStringLiteral("In Progress"), QStringLiteral("Closed")}, issue.status);
    auto* priority = AddWords(panel, QStringLiteral("issuePriority"), tr("Priority:"), {QString(), QStringLiteral("Low"), QStringLiteral("Normal"), QStringLiteral("High")}, issue.priority);
    auto* assigned = panel.AddText(QStringLiteral("issueAssigned"), tr("Assigned to:"), TextFrom(issue.assignedTo));
    if (!issue.comments.empty()) {
        panel.AddNote(QStringLiteral("issueComments"))->setText(CommentsOf(issue));
    }
    auto* comment = panel.AddLines(QStringLiteral("issueComment"), tr("New comment:"), {});
    auto settings = Settings();
    auto* name = panel.AddText(QStringLiteral("issueAuthor"), tr("Your name:"), settings.value(QLatin1String(kNameSetting)).toString());
    name->setToolTip(tr("Stands beside your issues and comments, also in BCF files. It can stay empty."));
    panel.SetHint(issue.parts.size() == 1 ? tr("It is about one part.") : tr("It is about %1 parts.").arg(issue.parts.size()));
    panel.SetCheck([&]() { return title->text().trimmed().isEmpty() ? tr("The issue needs a title.") : QString(); });
    if (!panel.Run()) {
        return false;
    }
    const auto author = name->text().trimmed();
    settings.setValue(QLatin1String(kNameSetting), author);
    issue.title = title->text().trimmed().toStdString();
    issue.description = text->toPlainText().trimmed().toStdString();
    issue.kind = kind->currentText().trimmed().toStdString();
    issue.status = status->currentText().trimmed().toStdString();
    issue.priority = priority->currentText().trimmed().toStdString();
    issue.assignedTo = assigned->text().trimmed().toStdString();
    if (issue.comments.empty() && issue.author.empty()) {
        issue.author = author.toStdString();
    }
    if (const auto said = comment->toPlainText().trimmed(); !said.isEmpty()) {
        issue.comments.push_back({bim::NewIssueId(), bim::IssueDate(), author.toStdString(), said.toStdString()});
    }
    return true;
}

void BuildingController::GoToIssue(const bim::BuildingIssue& issue) {
    std::vector<std::string> parts;
    std::copy_if(issue.parts.begin(), issue.parts.end(), std::back_inserter(parts), [&](const auto& id) { return record_.Building()->FindElement(id).has_value(); });
    SelectAll(std::move(parts));
    if (issue.view && workspace_.viewport_) {
        workspace_.viewport_->TurnTo(CameraFrom(*issue.view), true);
    }
}

void BuildingController::OpenIssueFile(ParameterDialog& panel) {
    const QString file = files::OpenFileName(&panel, tr("Open Issues"), {}, tr("BCF Files (*.bcf *.bcfzip)"));
    if (file.isEmpty()) {
        return;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        panel.SetMessage(picked.Error());
        return;
    }
    auto read = bim_engines::OpenIssues(std::filesystem::path(picked.ReadablePath().toStdU16String()), *record_.Building());
    if (!read) {
        panel.SetMessage(tr("%1 could not be opened: %2").arg(ShownFile(file), TextFrom(read.error)));
        return;
    }
    auto issues = Issues();
    const auto count = read.value.size();
    const auto added = bim::MergeIssues(issues, std::move(read.value));
    if (StoreIssues(issues, tr("Read %1 issues.").arg(count))) {
        panel.SetHint(tr("Read %1 issues, %2 of them new.").arg(count).arg(added));
    }
}

void BuildingController::SaveIssueFile(ParameterDialog& panel) {
    const QString file = files::SaveFileName(&panel, tr("Save Issues"), tr("Issues") + QStringLiteral(".bcf"), tr("BCF Files (*.bcf);;BCF Files (*.bcfzip)"));
    if (file.isEmpty()) {
        return;
    }
    const auto saved = WritePickedFile(file, [this](const std::filesystem::path& path) {
        const auto done = bim_engines::SaveIssues(Issues(), path);
        return done ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(done.error);
    });
    panel.SetMessage(saved ? QString() : TextFrom(saved.error));
    if (saved) {
        panel.SetHint(tr("Saved %1").arg(ShownFile(file)));
    }
}

BuildingController::IssueStep BuildingController::ListIssues(std::string& current) {
    ParameterDialog panel(tr("Issues"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "issues", {tr("Issue"), tr("Kind"), tr("Status"), tr("Assigned to")});
    auto* create = panel.AddButton(QStringLiteral("newIssue"), tr("New for Selected Parts..."));
    auto* edit = panel.AddButton(QStringLiteral("editIssue"), tr("Edit or Comment..."));
    auto* remove = panel.AddButton(QStringLiteral("deleteIssue"), tr("Delete"));
    auto* open = panel.AddButton(QStringLiteral("openIssues"), tr("Open BCF..."));
    auto* save = panel.AddButton(QStringLiteral("saveIssues"), tr("Save BCF..."));
    std::vector<bim::BuildingIssue> issues;
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        table->clear();
        issues = Issues();
        for (const auto& issue : issues) {
            auto* row = new QTreeWidgetItem(table, {TextFrom(issue.title), TextFrom(issue.kind), TextFrom(issue.status), TextFrom(issue.assignedTo)});
            row->setToolTip(0, TextFrom(issue.description));
            if (issue.id == current) {
                table->setCurrentItem(row);
            }
        }
        FitColumns(table);
        const bool isAny = table->currentItem() != nullptr;
        edit->setEnabled(isAny);
        remove->setEnabled(isAny);
        save->setEnabled(!issues.empty());
    };
    IssueStep next = IssueStep::Close;
    connect(table, &QTreeWidget::currentItemChanged, this, [&](QTreeWidgetItem* row) {
        if (const int at = row ? table->indexOfTopLevelItem(row) : -1; at >= 0) {
            const auto& issue = issues.at(static_cast<std::size_t>(at));
            current = issue.id;
            GoToIssue(issue);
            edit->setEnabled(true);
            remove->setEnabled(true);
        }
    });
    connect(create, &QPushButton::clicked, &panel, [&]() {
        next = IssueStep::New;
        panel.accept();
    });
    connect(edit, &QPushButton::clicked, &panel, [&]() {
        next = IssueStep::Edit;
        panel.accept();
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        std::erase_if(issues, [&](const auto& each) { return each.id == current; });
        StoreIssues(issues, tr("Deleted the issue. Undo brings it back."));
        list();
    });
    connect(open, &QPushButton::clicked, &panel, [&]() {
        OpenIssueFile(panel);
        list();
    });
    connect(save, &QPushButton::clicked, &panel, [&]() { SaveIssueFile(panel); });
    list();
    panel.SetHint(issues.empty() ? tr("There are no issues yet. Select parts and choose New, or open a BCF file from another program.") : QString());
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    return next;
}

void BuildingController::ShowIssues() {
    std::string current;
    for (auto next = ListIssues(current); next != IssueStep::Close; next = ListIssues(current)) {
        auto issues = Issues();
        auto known = std::find_if(issues.begin(), issues.end(), [&](const auto& each) { return each.id == current; });
        if (next == IssueStep::New) {
            known = issues.insert(issues.end(), NewIssue({}, "Remark", selected_));
        }
        if (known != issues.end() && AskIssue(*known)) {
            const auto id = known->id;
            if (StoreIssues(issues, tr("Saved the issue."))) {
                current = id;
            }
        }
    }
}

bool BuildingController::AddIssue(const QString& title, const std::string& kind, const QString& description, std::vector<std::string> parts) {
    auto issues = Issues();
    auto issue = NewIssue(title, kind, std::move(parts));
    issue.description = description.toStdString();
    issues.push_back(std::move(issue));
    return StoreIssues(issues, tr("Made an issue. Issues shows them all."));
}

void BuildingController::CheckRequirements() {
    const QString file = files::OpenFileName(ParameterDialog::HostOr(&workspace_), tr("Requirements"), {}, tr("IDS Files (*.ids *.xml)"));
    if (file.isEmpty()) {
        return;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        workspace_.Refuse(picked.Error());
        return;
    }
    const std::filesystem::path path(picked.ReadablePath().toStdU16String());
    bim::Result<std::vector<bim_engines::RequirementResult>> results;
    const auto building = coordination_->Counted(*record_.Building());
    if (!RunInBackground(&workspace_, tr("Requirements"), tr("Checking the building…"), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>& stop) { results = bim_engines::CheckRequirementsFile(building, path, &stop); })) {
        return;
    }
    if (!results) {
        workspace_.Refuse(tr("%1 could not be opened: %2").arg(ShownFile(file), TextFrom(results.error)));
        return;
    }
    ShowRequirements(results.value);
}

void BuildingController::ShowRequirements(const std::vector<bim_engines::RequirementResult>& results) {
    ParameterDialog panel(tr("Requirements"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "requirements", {tr("Requirement"), tr("Parts"), tr("Result")});
    table->setRootIsDecorated(true);
    auto* issue = panel.AddButton(QStringLiteral("requirementIssue"), tr("Make Issue"));
    issue->setEnabled(false);
    std::size_t met = 0;
    for (const auto& each : results) {
        met += each.IsMet() ? 1 : 0;
        const QString verdict = !each.failures.empty() ? tr("%1 do not fit").arg(each.failures.size()) : each.open.empty() ? tr("Met") : tr("Not checked");
        auto* row = new QTreeWidgetItem(table, {TextFrom(each.name), QString::number(each.checked), verdict});
        row->setToolTip(0, TextFrom(each.description));
        if (!each.open.empty()) {
            new QTreeWidgetItem(row, {TextFrom(each.open)});
        }
        for (const auto& failure : each.failures) {
            if (row->childCount() >= kMostRows) {
                break;
            }
            const auto part = record_.Building()->FindElement(failure.part);
            auto* line = new QTreeWidgetItem(row, {part ? TextFrom(part->name) : tr("Building"), {}, TextFrom(failure.reason)});
            line->setData(0, kId, TextFrom(failure.part));
        }
    }
    const auto resultAt = [&](QTreeWidgetItem* row) -> const bim_engines::RequirementResult* {
        auto* top = row && row->parent() ? row->parent() : row;
        const int at = top ? table->indexOfTopLevelItem(top) : -1;
        return at < 0 ? nullptr : &results.at(static_cast<std::size_t>(at));
    };
    const auto partsOf = [](const bim_engines::RequirementResult& result) {
        std::vector<std::string> parts;
        for (const auto& failure : result.failures) {
            if (!failure.part.empty()) {
                parts.push_back(failure.part);
            }
        }
        return parts;
    };
    connect(table, &QTreeWidget::currentItemChanged, this, [&](QTreeWidgetItem* row) {
        const auto* result = resultAt(row);
        issue->setEnabled(result && !result->failures.empty());
        if (result) {
            SelectAll(row->parent() ? std::vector{row->data(0, kId).toString().toStdString()} : partsOf(*result));
        }
    });
    connect(issue, &QPushButton::clicked, &panel, [&]() {
        const auto* result = resultAt(table->currentItem());
        if (result && !result->failures.empty() && AddIssue(TextFrom(result->name), "Error", TextFrom(result->failures.front().reason), partsOf(*result))) {
            panel.SetHint(tr("Made an issue. Issues shows them all."));
        }
    });
    FitColumns(table);
    table->setColumnWidth(0, std::min(table->columnWidth(0), 320));
    panel.SetHint(tr("%1 of %2 requirements are met.").arg(met).arg(results.size()));
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
