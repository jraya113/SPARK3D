// Symbols of the user's own, balloons, magnetic lines, and what the lists on a sheet show
#include "drawing_symbol_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

namespace {

bool IsUsed(const Drawing& drawing, int symbol) {
    return std::any_of(drawing.sheets.begin(), drawing.sheets.end(), [&](const Sheet& sheet) {
        return std::any_of(sheet.symbols.begin(), sheet.symbols.end(), [&](const drawing::Symbol& each) {
            const auto* own = std::get_if<drawing::OwnSign>(&each.sign);
            return own && own->symbol == symbol;
        });
    });
}

} // namespace

void DrawingSymbolCommands::EditBalloon(drawing::Symbol symbol) {
    ParameterDialog panel(tr("Balloon"), &workspace_);
    auto* shape = panel.AddChoice(QStringLiteral("shape"), tr("Shape:"), {tr("Circle"), tr("Circle with the quantity"), tr("Hexagon"), tr("Square"), tr("Only a line")});
    shape->setCurrentIndex(static_cast<int>(std::get<drawing::Balloon>(symbol.sign).shape));
    auto* all = panel.AddCheck(QStringLiteral("all"), tr("All balloons of this drawing, and new ones"), false);
    panel.AddNote(QStringLiteral("note"))->setText(tr("The number comes from the parts list. Drag the balloon or its arrow to move it."));
    const auto chosen = [&]() { return static_cast<drawing::BalloonShape>(std::max(0, shape->currentIndex())); };
    const bool accepted = workspace_.RunDrawingPanel(panel, tr("Balloon"), [&](Drawing& drawing, Sheet& sheet) {
        if (!all->isChecked()) {
            std::get<drawing::Balloon>(drawing::FindSymbol(sheet, symbol.id)->sign).shape = chosen();
            return;
        }
        for (auto& each : drawing.sheets) {
            for (auto& other : each.symbols) {
                if (auto* balloon = std::get_if<drawing::Balloon>(&other.sign)) {
                    balloon->shape = chosen();
                }
            }
        }
    });
    if (accepted && all->isChecked()) {
        workspace_.drawingCanvas_->SetBalloonShape(chosen());
    }
}

void DrawingSymbolCommands::EditMagneticLine(int id) {
    ParameterDialog panel(tr("Magnetic Line"), &workspace_);
    auto* even = panel.AddCheck(QStringLiteral("even"), tr("Even distances"), drawing::FindMagnet(workspace_.drawingCanvas_->CurrentSheet(), id)->isEven);
    panel.AddNote(QStringLiteral("note"))->setText(tr("Drag a note, a balloon or a symbol onto the line, and it sticks. The line is only on the screen, not on paper."));
    workspace_.RunDrawingPanel(panel, tr("Magnetic Line"), [&](Drawing&, Sheet& sheet) {
        drawing::FindMagnet(sheet, id)->isEven = even->isChecked();
        drawing::PutOnMagnets(sheet);
    });
}

// --- Symbols of the user's own ---

void DrawingSymbolCommands::OnOwnSymbol() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto symbols = workspace_.drawing_.Get().symbols;
    ParameterDialog panel(tr("My Symbols"), &workspace_);
    QStringList names;
    for (const auto& symbol : symbols) {
        names << QString::fromStdString(symbol.name);
    }
    const int fromSheet = static_cast<int>(names.size());
    names << tr("New, from what is drawn on this sheet") << tr("New, from a DXF file");
    auto* which = panel.AddChoice(QStringLiteral("symbol"), tr("Symbol:"), names);
    auto* remove = panel.AddCheck(QStringLiteral("remove"), tr("Delete this symbol from the drawing"), false);
    auto* note = panel.AddNote(QStringLiteral("note"));
    note->setTextFormat(Qt::PlainText);
    const auto explain = [&]() {
        const int now = which->currentIndex();
        panel.SetShown(remove, now < fromSheet);
        note->setText(now < fromSheet    ? tr("Press OK, and click where the symbol goes.")
                      : now == fromSheet ? tr("Draw the symbol with Line, Rectangle, Circle, Arc and Text first. Then press OK, and draw a frame around it. A text in angle brackets, "
                                              "such as <PART>, asks for its value each time.")
                                         : tr("Uses the lines, circles, arcs and texts of the file. A text in angle brackets, such as <PART>, asks for its value each time."));
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, explain);
    explain();
    panel.SetCheck([&]() {
        const int now = which->currentIndex();
        return now < fromSheet && remove->isChecked() && IsUsed(workspace_.drawing_.Get(), symbols[static_cast<std::size_t>(now)].id)
                   ? tr("This symbol is still on a sheet. Delete it there first.")
                   : QString();
    });
    if (!panel.Run()) {
        return;
    }
    const int now = which->currentIndex();
    if (now < fromSheet) {
        const int id = symbols[static_cast<std::size_t>(now)].id;
        if (remove->isChecked()) {
            workspace_.drawingCanvas_->Edit(tr("Delete Symbol"), [&](Drawing& drawing, Sheet&) { std::erase_if(drawing.symbols, [&](const auto& each) { return each.id == id; }); });
        } else {
            workspace_.drawingCanvas_->PlaceOwnSymbol(id);
        }
        return;
    }
    if (now == fromSheet) {
        const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
        if (sheet.sketches.empty() && sheet.notes.empty()) {
            workspace_.Refuse(tr("There is nothing drawn on this sheet. Draw the symbol with Line, Rectangle, Circle, Arc and Text first."));
            return;
        }
        workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::SymbolFrame);
        return;
    }
    const QString file = files::OpenFileName(&workspace_, tr("Open Symbol"), QString(), tr("DXF Files (*.dxf)"));
    if (file.isEmpty()) {
        return;
    }
    auto read = drawing::ReadTitleBlockDxf(ToPath(PickedFile(file).ReadablePath()));
    if (!read) {
        workspace_.Refuse(tr("%1 was not opened. %2").arg(QFileInfo(file).fileName(), QString::fromStdString(read.error)));
        return;
    }
    if (const auto& sheet = workspace_.drawingCanvas_->CurrentSheet(); read.value.block.width > sheet.width || read.value.block.height > sheet.height) {
        workspace_.Refuse(tr("The symbol is %1 x %2. That is larger than the sheet.").arg(viewport::LengthText(read.value.block.width, workspace_.Unit(), 0), viewport::LengthText(read.value.block.height, workspace_.Unit(), 0)));
        return;
    }
    MakeOwnSymbol(std::move(read.value.block));
}

void DrawingSymbolCommands::MakeOwnSymbol(std::optional<drawing::OwnTitleBlock> shape) {
    if (!shape) {
        workspace_.Refuse(tr("There are no lines and no texts inside this frame. They have to lie in it completely, and texts with an arrow do not count."));
        return;
    }
    std::vector<std::string> taken;
    for (const auto& symbol : workspace_.drawing_.Get().symbols) {
        taken.push_back(symbol.name);
    }
    ParameterDialog panel(tr("New Symbol"), &workspace_);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), QString::fromStdString(drawing::FreeStyleName(taken, tr("Symbol").toStdString())));
    name->selectAll();
    panel.SetCheck([&]() {
        const std::string typed = name->text().trimmed().toStdString();
        return typed.empty() || std::find(taken.begin(), taken.end(), typed) != taken.end() ? tr("Give the symbol a name that no other one has.") : QString();
    });
    if (!panel.Run()) {
        return;
    }
    int added = 0;
    workspace_.drawingCanvas_->Edit(tr("New Symbol"), [&](Drawing& drawing, Sheet&) { added = drawing::AddOwnSymbol(drawing, name->text().trimmed().toStdString(), std::move(*shape)); });
    workspace_.drawingCanvas_->PlaceOwnSymbol(added);
}

void DrawingSymbolCommands::EditOwnSign(drawing::Symbol symbol) {
    auto sign = std::get<drawing::OwnSign>(symbol.sign);
    const auto* own = drawing::FindOwnSymbol(workspace_.drawing_.Get(), sign.symbol);
    if (!own) {
        workspace_.Refuse(tr("The drawing no longer has this symbol."));
        return;
    }
    const QString title = QString::fromStdString(own->name);
    ParameterDialog panel(title, &workspace_);
    std::vector<std::pair<std::string, QLineEdit*>> values;
    for (const auto& field : drawing::ExtraFields(*own->shape)) {
        const auto known = sign.values.find(field);
        const QString text = QString::fromStdString(field);
        values.emplace_back(field, panel.AddText(QStringLiteral("value_") + text, text + QLatin1Char(':'), known == sign.values.end() ? QString() : QString::fromStdString(known->second)));
    }
    auto* scale = panel.AddNumber(QStringLiteral("scale"), tr("Size:"), QStringLiteral(" x"), sign.scale, 0.01, 100.0);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Turned by:"), sign.angle, -360.0, 360.0);
    auto* leader = panel.AddCheck(QStringLiteral("leader"), tr("With an arrow"), sign.hasLeader);
    panel.SetShown(leader, symbol.id != 0 && symbol.view != 0); // A new one has what was clicked.
    workspace_.RunDrawingPanel(panel, title, [&](Drawing& drawing, Sheet& sheet) {
        sign.values.clear();
        for (const auto& [field, line] : values) {
            sign.values[field] = line->text().trimmed().toStdString();
        }
        sign.scale = scale->value();
        sign.angle = angle->value();
        sign.hasLeader = leader->isChecked();
        symbol.sign = sign;
        if (symbol.id == 0) {
            workspace_.drawingCanvas_->Stick(sheet, drawing::AddSymbol(drawing, sheet, symbol));
        } else {
            *drawing::FindSymbol(sheet, symbol.id) = symbol;
        }
    });
}

} // namespace spark3d::ui::desktop
