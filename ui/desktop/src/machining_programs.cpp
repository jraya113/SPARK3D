// Programs of the CAM tab: they are planned, checked by reading them back, watched and saved.
#include "machining_outcome.hpp"

#include "background_work.hpp"
#include "file_dialogs.hpp"
#include "machining_view.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "program_player.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::FlatOutline;
using machining::Controller;
using machining::MachineKind;

namespace {

constexpr double kMeshTolerance = 0.005; // In mm. The check allows 0.03

machining::ProgramFile ForMachine(machining::ProgramFile file, const machining::Machine& machine) {
    if (machine.controller == Controller::Mach3) { // It runs on Windows and wants its line ends.
        std::string text;
        for (const char c : file.text) {
            text += c == '\n' ? std::string("\r\n") : std::string(1, c);
        }
        file.text = std::move(text);
    }
    return file;
}

} // namespace

kernel::Result<FlatOutline> CuttingOutline(const document::ICommandSession& session, const std::string& bodyId) {
    const auto features = session.ListFeatures();
    if (const auto rule = document::FindSheetMetalRule(features, bodyId)) {
        const auto pattern = document::FlatPatternOf(session, bodyId);
        if (!pattern) {
            return kernel::Result<FlatOutline>::Failure(pattern.error);
        }
        auto outline = kernel::OutlineOf(pattern.value.outline);
        if (outline) {
            outline.value.thickness = rule->thicknessMm;
        }
        return outline;
    }
    const auto shape = session.GetBodyShape(bodyId);
    return shape ? kernel::FindFlatOutline(shape.value) : kernel::Result<FlatOutline>::Failure(shape.error);
}

std::optional<double> ThicknessOf(const document::ICommandSession& session, const std::string& bodyId) {
    const auto outline = CuttingOutline(session, bodyId);
    return outline ? std::optional(outline.value.thickness) : std::nullopt;
}

std::shared_ptr<MachiningController::Outcome> MachiningController::MillOutcome(const machining::MachiningPlan& plan, std::size_t setup, bool& isStopped) {
    std::map<std::string, kernel::Shape> shapes;
    for (const auto& each : plan.mill) {
        if (auto shape = workspace_.session_.GetBodyShape(each.bodyId)) {
            shapes[each.bodyId] = std::move(shape.value);
        }
    }
    auto out = std::make_shared<Outcome>();
    out->millSetup = plan.mill[setup];
    out->mill.emplace();
    isStopped = !RunInBackground(&workspace_, tr("Simulate"), tr("Planning the way of the tools and checking the program…"), QStringLiteral("camProgress"),
                                 [&](const std::atomic<bool>& canceled) {
                                     const auto mesh = [&](const std::string& body) {
                                         const auto shape = shapes.find(body);
                                         auto made = shape == shapes.end() ? kernel::Result<kernel::Triangles>::Failure({})
                                                                           : kernel::MeshFromShape(shape->second, kMeshTolerance);
                                         return made ? std::move(made.value) : kernel::Triangles{};
                                     };
                                     *out->mill = machining::RunMill(plan, setup, mesh, &canceled);
                                 });
    return out;
}

std::shared_ptr<MachiningController::Outcome> MachiningController::FlatOutcome(const machining::FlatSetup& setup, bool& isStopped) {
    auto out = std::make_shared<Outcome>();
    out->flatSetup = setup;
    out->flat.emplace();
    std::vector<machining::FlatPart> parts;
    for (const auto& item : setup.items) {
        auto outline = CuttingOutline(workspace_.session_, item.bodyId);
        const QString name = workspace_.NameOfPart(item.bodyId);
        if (!outline) {
            out->flat->problem = tr("%1 cannot be cut from a sheet: %2").arg(name, QString::fromStdString(outline.error)).toStdString();
            return out;
        }
        parts.push_back({name.toStdString(), std::move(outline.value), item.quantity, item.canTurn});
    }
    isStopped = !RunInBackground(&workspace_, tr("Simulate"), tr("Laying the parts on sheets and checking the programs…"), QStringLiteral("camProgress"),
                                 [&](const std::atomic<bool>& canceled) { *out->flat = machining::RunFlat(setup, parts, &canceled); });
    return out;
}

std::shared_ptr<const MachiningController::Outcome> MachiningController::Compute() {
    const auto row = ChosenSetup();
    if (row.setup < 0) {
        return nullptr;
    }
    const auto contents = workspace_.session_.ContentId();
    auto text = workspace_.session_.Record(machining::kMachiningRecord);
    if (!last_ || last_->contents != contents || last_->plan != text || last_->row != row) {
        const auto plan = Plan();
        const auto at = static_cast<std::size_t>(row.setup);
        bool isStopped = false;
        auto made = row.isFlat ? FlatOutcome(plan.flat[at], isStopped) : MillOutcome(plan, at, isStopped);
        if (isStopped) {
            return nullptr;
        }
        made->contents = contents;
        made->plan = std::move(text);
        made->row = row;
        last_ = std::move(made);
    }
    if (!last_->Problem().empty()) {
        workspace_.Refuse(QString::fromStdString(last_->Problem()));
        return nullptr;
    }
    return last_;
}

std::vector<WatchedPrograms> MachiningController::Watched(const Outcome& outcome) {
    std::vector<WatchedPrograms> out;
    if (outcome.mill) {
        const auto& result = *outcome.mill;
        auto& one = out.emplace_back();
        one.files = result.files;
        one.issues = result.review.issues;
        one.fileOfIssue = result.review.files;
        one.tools = outcome.millSetup.tools;
        one.before = result.before;
        one.times = std::make_unique<machining::ProgramTimes>(one.files, outcome.Machine());
        const bool isDone = RunInBackground(&workspace_, tr("Simulate"), tr("Cutting the block…"), QStringLiteral("camProgress"), [&](const std::atomic<bool>& canceled) {
            one.block = std::make_unique<machining::BlockReplay>(*one.times, one.files, one.before, one.tools, &canceled);
        });
        return isDone ? std::move(out) : std::vector<WatchedPrograms>{};
    }
    const auto& sheet = outcome.flatSetup.sheet;
    const kernel::BoundingBox box{{0.0, 0.0, -sheet.thickness}, {sheet.width, sheet.depth, 0.0}};
    for (std::size_t i = 0; i < outcome.flat->sheets.size(); ++i) {
        const auto& each = outcome.flat->sheets[i];
        auto& one = out.emplace_back();
        one.title = tr("Sheet %1 of %2").arg(i + 1).arg(outcome.flat->sheets.size());
        one.files = {each.file};
        one.issues = each.review.issues;
        one.before = machining::FullBlock(box, machining::GridOver(box, std::max(sheet.width, sheet.depth) / 2.0));
        one.times = std::make_unique<machining::ProgramTimes>(one.files, outcome.Machine());
    }
    return out;
}

QString MachiningController::Summary(const Outcome& outcome) const {
    QStringList lines;
    const auto minutes = [](double seconds) { return tr("about %1 min").arg(seconds / 60.0, 0, 'f', 1); };
    if (outcome.mill) {
        const double left = outcome.mill->review.mostLeft / document::MillimetersIn(workspace_.Unit());
        lines << tr("Programs: %1, %2.").arg(outcome.mill->files.size()).arg(minutes(outcome.mill->review.seconds));
        lines << tr("Most material left on the part: %1 %2.").arg(QString::number(left, 'g', 3), QLatin1String(document::SymbolOf(workspace_.Unit())));
    } else {
        double seconds = 0.0;
        for (const auto& sheet : outcome.flat->sheets) {
            seconds += sheet.review.seconds;
        }
        lines << tr("Sheets: %1, %2.").arg(outcome.flat->sheets.size()).arg(minutes(seconds));
    }
    lines << (outcome.IsBlocked() ? tr("The check has found faults, so the program cannot be saved.") : tr("The check has found nothing that would damage the part."));
    for (const auto& note : outcome.Notes()) {
        lines << QString::fromStdString(note);
    }
    return lines.join(QLatin1Char('\n'));
}

void MachiningController::Simulate() {
    const auto outcome = Compute();
    if (!outcome) {
        return;
    }
    auto programs = Watched(*outcome);
    if (programs.empty()) {
        return;
    }
    std::unique_ptr<MachiningView> view;
    if (workspace_.viewport_) {
        const auto body = outcome->mill ? outcome->millSetup.bodyId : outcome->flatSetup.items.front().bodyId;
        view = std::make_unique<MachiningView>(*workspace_.viewport_, body, outcome->mill ? outcome->mill->frame : machining::Frame{},
                                               [this](const viewport::CameraState& camera) { return workspace_.viewCube_->InProjection(camera); });
    }
    ParameterDialog panel(tr("Simulate"), &workspace_);
    panel.FitWidth();
    panel.AddWidget(new ProgramPlayer(std::move(programs), view.get(), &panel));
    auto* note = panel.AddNote(QStringLiteral("camSummary"));
    note->setTextFormat(Qt::PlainText);
    note->setText(Summary(*outcome));
    auto* save = panel.AddButton(QStringLiteral("camSave"), tr("Save Program..."));
    save->setEnabled(!outcome->IsBlocked());
    connect(save, &QPushButton::clicked, &panel, [this, outcome]() { Save(*outcome); });
    if (outcome->flat) {
        auto* dxf = panel.AddButton(QStringLiteral("camDxf"), tr("Save Sheets as DXF..."));
        connect(dxf, &QPushButton::clicked, &panel, [this, outcome]() { SaveDxf(*outcome); });
    }
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

void MachiningController::Save(const Outcome& outcome) {
    if (outcome.IsBlocked()) {
        workspace_.Refuse(tr("The check has found faults, so the program cannot be saved. Simulate shows them."));
        return;
    }
    QMessageBox reminder(QMessageBox::Warning, tr("Save Program"),
                         tr("The check knows only the block, the tools and the machine that you entered. It cannot see clamps, a wrong zero point, or "
                            "a tool that is worn or in the wrong place.\n\nRun the program above the material first, and stay near the stop button."),
                         QMessageBox::Save | QMessageBox::Cancel, ParameterDialog::HostOr(&workspace_));
    reminder.setObjectName(QStringLiteral("camReminder"));
    if (reminder.exec() != QMessageBox::Save) {
        return;
    }
    const auto& machine = outcome.Machine();
    const QString ending = machine.controller == Controller::LinuxCnc ? QStringLiteral(".ngc") : QStringLiteral(".nc");
    std::vector<std::pair<QString, std::string>> files;
    const auto add = [&](const machining::ProgramFile& file) { files.emplace_back(QString::fromStdString(file.name) + ending, ForMachine(file, machine).text); };
    if (outcome.mill) {
        for (const auto& file : outcome.mill->files) {
            add(file);
        }
    } else {
        for (const auto& sheet : outcome.flat->sheets) {
            add(sheet.file);
        }
    }
    Write(files, tr("Save Program"), tr("G-code (*%1)").arg(ending));
}

void MachiningController::SaveDxf(const Outcome& outcome) {
    std::vector<std::pair<QString, std::string>> files;
    for (const auto& sheet : outcome.flat->sheets) {
        files.emplace_back(QString::fromStdString(sheet.file.name) + QStringLiteral(".dxf"), sheet.dxf);
    }
    Write(files, tr("Save Sheets as DXF"), tr("Drawing (*.dxf)"));
}

void MachiningController::Write(const std::vector<std::pair<QString, std::string>>& files, const QString& title, const QString& filter) {
    QWidget* const over = ParameterDialog::HostOr(&workspace_);
    std::vector<std::pair<QString, std::string>> paths;
    if (files.size() == 1) {
        if (const QString path = files::SaveFileName(over, title, files.front().first, filter); !path.isEmpty()) {
            paths.emplace_back(path, files.front().second);
        }
    } else if (const QString folder = files::ExistingDirectory(over, tr("%1: folder for %2 files").arg(title).arg(files.size())); !folder.isEmpty()) {
        QStringList taken;
        for (const auto& [name, text] : files) {
            paths.emplace_back(QDir(folder).filePath(name), text);
            if (QFileInfo::exists(paths.back().first)) {
                taken << name;
            }
        }
        if (!taken.isEmpty() &&
            QMessageBox::question(over, title, tr("The folder already has these files. Replace them?\n%1").arg(taken.join(QLatin1Char('\n')))) != QMessageBox::Yes) {
            return;
        }
    }
    for (const auto& [path, text] : paths) {
        if (const auto written = WritePickedText(path, QByteArray::fromStdString(text)); !written) {
            workspace_.Refuse(tr("%1 could not be written: %2").arg(ShownFile(path), QString::fromStdString(written.error)));
            return;
        }
    }
    if (!paths.empty()) {
        emit workspace_.StatusMessage(tr("Saved %1 files.").arg(paths.size()));
    }
}

} // namespace spark3d::ui::desktop
