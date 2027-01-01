// The tables of a drawing.
#include "drawing_table_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::View;

// --- Tables ---

void DrawingTableCommands::OnPartsList() {
    if (workspace_.drawingFile_ ? workspace_.RequireBodiesToDraw() : workspace_.RequireBodies()) {
        AddModelTable(drawing::TableKind::Parts, tr("Parts List"));
    }
}

void DrawingTableCommands::OnWeldTable() {
    workspace_.GoToSheet();
    const auto annotations = workspace_.drawingCanvas_->CurrentModel().Annotations(workspace_.DrawnIdInUse());
    if (std::none_of(annotations.begin(), annotations.end(), [](const auto& each) { return each.weld && each.weld->length > 0.0; })) {
        workspace_.Refuse(tr("The model has no welds. Add them with Annotate > Weld Symbol, and pick both faces of the joint."));
        return;
    }
    AddModelTable(drawing::TableKind::Welds, tr("Weld Table"));
}

void DrawingTableCommands::OnCutTable() {
    workspace_.GoToSheet();
    if (drawing::InfoOf(workspace_.DrawingInfo(), workspace_.DrawnIdInUse()).cuts.empty()) {
        workspace_.Refuse(tr("The cut list is for frames, pipes and cables. The model has none of them."));
        return;
    }
    AddModelTable(drawing::TableKind::Cuts, tr("Cut List"));
}

void DrawingTableCommands::OnHarnessSheet() {
    const auto info = workspace_.DrawingInfo();
    if (info.harnesses.empty()) {
        workspace_.Refuse(tr("The model has no cable. Make one with Design > Harness first."));
        return;
    }
    workspace_.GoToSheet();
    ParameterDialog panel(tr("Harness Drawing"), &workspace_);
    QStringList names;
    for (const auto& harness : info.harnesses) {
        names << QString::fromStdString(harness.name);
    }
    auto* cable = panel.AddChoice(QStringLiteral("harness"), tr("Cable:"), names);
    auto* board = panel.AddCheck(QStringLiteral("board"), tr("Cable laid flat"), true);
    auto* wires = panel.AddCheck(QStringLiteral("wires"), tr("Wire list"), true);
    auto* pins = panel.AddCheck(QStringLiteral("pins"), tr("Connector table"), true);
    auto* scale = AddScale(panel, tr("Automatic"));
    const auto chosen = [&]() -> const drawing::HarnessSheet& { return info.harnesses[static_cast<std::size_t>(std::max(0, cable->currentIndex()))]; };
    std::vector<int> added;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        std::vector<drawing::TableKind> kinds;
        if (board->isChecked()) {
            kinds.push_back(drawing::TableKind::Harness);
        }
        if (wires->isChecked()) {
            kinds.push_back(drawing::TableKind::HarnessWires);
        }
        if (pins->isChecked()) {
            kinds.push_back(drawing::TableKind::HarnessPins);
        }
        added = drawing::PlaceHarness(drawing, sheet, info, chosen().id, kinds, ScaleOf(scale).value_or(0.0));
    };
    const auto update = [&]() {
        panel.SetShown(cable, names.size() > 1);
        panel.SetShown(scale, board->isChecked());
        panel.SetMessage(board->isChecked() && !chosen().problem.empty() ? QString::fromStdString(chosen().problem) + QLatin1Char('.') : QString());
        Drawing preview = workspace_.drawing_.Get();
        change(preview, preview.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(preview));
    };
    panel.SetCheck([&]() {
        if (!board->isChecked() && !wires->isChecked() && !pins->isChecked()) {
            return tr("Choose at least one part of the drawing.");
        }
        return board->isChecked() && !ScaleOf(scale) && scale->currentText() != scale->itemText(0) ? ScaleHelp() : QString();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, update);
    update();
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Harness Drawing"), change);
        if (!added.empty()) {
            workspace_.drawingCanvas_->SelectItem(added.front());
        }
        emit workspace_.StatusMessage(tr("The drawing follows the cable. Drag its parts to move them."));
    }
}

void DrawingTableCommands::EditHarnessScale(int id) {
    ParameterDialog panel(tr("Harness Drawing"), &workspace_);
    auto* scale = AddScale(panel, QString());
    scale->setCurrentText(QString::fromStdString(drawing::ScaleText(drawing::FindTable(workspace_.drawingCanvas_->CurrentSheet(), id)->scale)));
    panel.SetCheck([&]() { return ScaleOf(scale) ? QString() : ScaleHelp(); });
    if (panel.Run()) {
        workspace_.drawingCanvas_->Edit(tr("Harness Drawing"), [&](Drawing&, Sheet& sheet) {
            if (auto* table = drawing::FindTable(sheet, id)) {
                table->scale = ScaleOf(scale).value_or(table->scale);
            }
        });
    }
}

void DrawingTableCommands::AddModelTable(drawing::TableKind kind, const QString& title) {
    workspace_.GoToSheet();
    const auto& shown = workspace_.drawingCanvas_->CurrentSheet();
    const auto& tables = shown.tables;
    // In a drawing of several files, a table belongs to the file that this view shows.
    const int source = workspace_.DrawnIdInUse();
    const auto* used = drawing::FindView(shown, workspace_.drawingCanvas_->Selected());
    for (const auto& each : shown.views) {
        used = !used && drawing::SourceOf(shown, each) == source ? &each : used;
    }
    // A view of some of the bodies has lists of its own.
    const auto bodies = used ? drawing::BodiesOf(shown, *used) : std::vector<std::string>{};
    int view = 0;
    if (workspace_.drawingFile_ || !bodies.empty()) {
        for (const auto& each : shown.views) {
            const bool isAlike = drawing::SourceOf(shown, each) == source && drawing::BodiesOf(shown, each) == bodies;
            view = view == 0 && isAlike ? each.id : view;
        }
    }
    const auto old = std::find_if(tables.begin(), tables.end(), [&](const drawing::Table& table) {
        const auto* of = drawing::FindView(shown, table.view);
        return table.kind == kind && (of ? drawing::SourceOf(shown, *of) == source && drawing::BodiesOf(shown, *of) == bodies : !workspace_.drawingFile_ && bodies.empty());
    });
    if (old != tables.end()) {
        workspace_.drawingCanvas_->SelectItem(old->id);
        emit workspace_.StatusMessage(tr("This sheet already has this table."));
        return;
    }
    int added = 0;
    workspace_.drawingCanvas_->Edit(title, [&](Drawing& drawing, Sheet& sheet) {
        added = drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), view, {}, {}});
        drawing::MoveToFreePlace(drawing, static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex()), added, workspace_.drawingCanvas_->CurrentModel(), workspace_.DrawingInfo());
    });
    workspace_.drawingCanvas_->SelectItem(added);
    emit workspace_.StatusMessage(tr("The list follows the model. Drag it to move it."));
}

void DrawingTableCommands::OnRevisionTable() {
    workspace_.GoToSheet();
    const auto kind = drawing::TableKind::Revisions;
    const auto& tables = workspace_.drawingCanvas_->CurrentSheet().tables;
    const auto old = std::find_if(tables.begin(), tables.end(), [&](const drawing::Table& table) { return table.kind == kind; });
    const int id = old == tables.end() ? 0 : old->id;
    const auto lines = old == tables.end() ? std::vector<drawing::Revision>{} : old->revisions;
    // A comes first, and after B comes C. After 4 comes 5.
    const std::string last = lines.empty() ? drawing::LastRevision(workspace_.drawing_.Get()) : lines.back().name;
    bool isNumber = false;
    const int number = QString::fromStdString(last).toInt(&isNumber);
    const std::string next = isNumber                                              ? std::to_string(number + 1)
                             : last.size() == 1 && last[0] >= 'A' && last[0] < 'Z' ? std::string(1, static_cast<char>(last[0] + 1))
                             : last.empty()                                        ? std::string("A")
                                                                                   : std::string();
    const drawing::Revision fresh{next, {}, workspace_.DrawingInfo().date};

    ParameterDialog panel(tr("Revision Table"), &workspace_);
    QStringList names{tr("New revision")};
    for (const auto& line : lines) {
        names << QString::fromStdString(line.name + "  " + line.description);
    }
    auto* which = panel.AddChoice(QStringLiteral("entry"), tr("Line:"), names);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Revision:"), QString::fromStdString(fresh.name));
    auto* description = panel.AddText(QStringLiteral("description"), tr("Description:"), QString());
    auto* date = panel.AddText(QStringLiteral("date"), tr("Date:"), QString::fromStdString(fresh.date));
    auto* remove = panel.AddCheck(QStringLiteral("remove"), tr("Remove this line"), false);
    panel.SetShown(remove, false);
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        const int table = id != 0 ? id : drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), 0, {}, {}});
        auto& revisions = drawing::FindTable(sheet, table)->revisions;
        const drawing::Revision line{name->text().trimmed().toStdString(), description->text().trimmed().toStdString(), date->text().trimmed().toStdString()};
        const int index = which->currentIndex() - 1;
        if (index < 0) {
            revisions.push_back(line);
        } else if (remove->isChecked()) {
            revisions.erase(revisions.begin() + index);
        } else {
            revisions[static_cast<std::size_t>(index)] = line;
        }
    };
    const auto preview = [&]() {
        Drawing shown = workspace_.drawing_.Get();
        change(shown, shown.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(shown));
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        const auto& line = index > 0 ? lines[static_cast<std::size_t>(index - 1)] : fresh;
        {
            const QSignalBlocker quietName(name);
            const QSignalBlocker quietDescription(description);
            const QSignalBlocker quietDate(date);
            const QSignalBlocker quietRemove(remove);
            name->setText(QString::fromStdString(line.name));
            description->setText(QString::fromStdString(line.description));
            date->setText(QString::fromStdString(line.date));
            remove->setChecked(false);
        }
        panel.SetShown(remove, index > 0);
        preview();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    panel.SetCheck([&]() { return name->text().trimmed().isEmpty() ? tr("Write the revision first.") : QString(); });
    preview(); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Revision Table"), change);
    }
}

void DrawingTableCommands::OnBendTable() {
    workspace_.GoToSheet();
    const auto kind = drawing::TableKind::Bends;
    const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
    const View* view = nullptr;
    const View* listed = nullptr;
    for (const int id : workspace_.ViewsToChange()) {
        const auto* each = drawing::FindView(sheet, id);
        if (each->flat.empty()) {
            continue;
        }
        const bool hasTable = std::any_of(sheet.tables.begin(), sheet.tables.end(), [&](const auto& table) { return table.kind == kind && table.view == id; });
        if (hasTable) {
            listed = each;
        } else if (!view) {
            view = each;
        }
    }
    if (!view && listed) {
        const auto table = std::find_if(sheet.tables.begin(), sheet.tables.end(), [&](const auto& each) { return each.kind == kind && each.view == listed->id; });
        workspace_.drawingCanvas_->SelectItem(table->id);
        emit workspace_.StatusMessage(tr("This sheet already has this table."));
        return;
    }
    if (!view) {
        workspace_.Refuse(tr("A bend table belongs to a flat pattern. Add one with Drawing > Flat Pattern first."));
        return;
    }
    if (workspace_.drawingCanvas_->CurrentModel().Geometry(sheet, *view)->bends.empty()) {
        workspace_.Refuse(tr("This part has no bends."));
        return;
    }
    int added = 0;
    const int of = view->id;
    workspace_.drawingCanvas_->Edit(tr("Bend Table"), [&](Drawing& drawing, Sheet& shown) {
        added = drawing::AddTable(drawing, shown, {0, kind, drawing::TablePlace(shown, kind), of, {}, {}});
        drawing::MoveToFreePlace(drawing, static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex()), added, workspace_.drawingCanvas_->CurrentModel(), workspace_.DrawingInfo());
    });
    workspace_.drawingCanvas_->SelectItem(added);
    emit workspace_.StatusMessage(tr("The list follows the model. Drag it to move it."));
}

void DrawingTableCommands::OnVersionsTable() {
    workspace_.GoToSheet();
    const auto& info = workspace_.drawingCanvas_->Info();
    const auto source = info.sources.find(workspace_.DrawnIdInUse());
    if (source == info.sources.end() ? info.versions.empty() : source->second.versions.empty()) {
        workspace_.Refuse(tr("This part has only one size. Give it more with Table of Sizes in the Manage tab first."));
        return;
    }
    AddModelTable(drawing::TableKind::Versions, tr("Table of Sizes"));
}

} // namespace spark3d::ui::desktop
