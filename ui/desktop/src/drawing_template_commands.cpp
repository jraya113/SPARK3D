#include "drawing_sheet_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "file_dialogs.hpp"
#include "new_drawing_dialog.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QTabWidget>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::View;

namespace {

/// The template of new drawings, as the text of a template file. Without it they get the standard sheet.
const QString kStartTemplate = QStringLiteral("drawing/template");
const QString kSuffix = QStringLiteral("spark3dsheet");

QString TemplateFilter() {
    return DesktopWorkspace::tr("Spark Designer Sheet Templates (*.%1)").arg(kSuffix);
}

QString DxfFilter() {
    return DesktopWorkspace::tr("DXF Files (*.dxf)");
}

/// Asks where to save.
QString AskWhereToSave(QWidget* parent, const QString& title, const QString& name, const QString& filter, const QString& suffix) {
    files::Dialog dialog(parent, title, name + QLatin1Char('.') + suffix, filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.SetEnding(suffix);
    dialog.selectFile(name + QLatin1Char('.') + suffix);
    return dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty() ? dialog.selectedFiles().front() : QString();
}

void RememberStart(const Drawing* start) {
    auto settings = Settings();
    if (start) {
        settings.setValue(kStartTemplate, QString::fromStdString(drawing::Serialize(*start)));
    } else {
        settings.remove(kStartTemplate);
    }
}

} // namespace

bool DrawingSheetCommands::IsDrawingUntouched() const {
    return !workspace_.drawingStarted_ && !workspace_.drawing_.CanUndo() && drawing::Serialize(workspace_.drawing_.Get()) == drawing::Serialize(FreshDrawing());
}

std::optional<Drawing> DrawingSheetCommands::AskForPaper(bool isEmpty) {
    NewDrawingDialog dialog(drawing::NewDrawing(), StartTemplate(), isEmpty ? workspace_.UnitOfNewDocuments() : workspace_.Unit(), isEmpty, workspace_.byTouch_, ParameterDialog::HostOr(&workspace_));
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    if (isEmpty) {
        workspace_.RememberUnit(dialog.Unit());
    }
    return dialog.Chosen();
}

bool DrawingSheetCommands::StartDrawing() {
    const bool isEmpty = workspace_.session_.ListFeatures().empty(); // Otherwise the drawing has the unit of the model.
    const auto paper = AskForPaper(isEmpty);
    if (!paper) {
        return false;
    }
    if (isEmpty) {
        workspace_.UseUnitOfNewDocuments();
    }
    workspace_.drawing_.Reset(*paper);
    workspace_.drawingStarted_ = true;
    if (workspace_.drawingCanvas_) {
        workspace_.drawingCanvas_->ShowSheet(0);
    }
    emit workspace_.DocumentMutated();
    return true;
}

std::optional<Drawing> DrawingSheetCommands::StartTemplate() const {
    const QString text = Settings().value(kStartTemplate).toString();
    if (!text.isEmpty()) {
        if (auto start = drawing::Parse(text.toStdString())) {
            return std::move(start.value);
        }
    }
    return std::nullopt;
}

Drawing DrawingSheetCommands::FreshDrawing() const {
    if (auto start = StartTemplate()) {
        return *std::move(start);
    }
    auto drawing = drawing::NewDrawing();
    if (workspace_.Unit() == document::LengthUnit::Inch) {
        const auto sheet = std::find_if(drawing::kSheetSizes.begin(), drawing::kSheetSizes.end(),
                                        [](const auto& size) { return std::string_view(size.name) == "ANSI B"; });
        drawing.sheets.front().width = sheet->width;
        drawing.sheets.front().height = sheet->height;
    }
    return drawing;
}

void DrawingSheetCommands::OnOpenTemplate() {
    workspace_.GoToSheet();
    ParameterDialog panel(tr("Open Template"), &workspace_);
    auto* from = panel.AddChoice(QStringLiteral("template"), tr("Template:"), {tr("From a file"), tr("Standard sheet")});
    auto* start = panel.AddCheck(QStringLiteral("start"), tr("Start new drawings with it"), false);
    panel.AddNote(QStringLiteral("note"))
        ->setText(tr("The sheet gets the paper, the notes and the tables of the template. All sheets get its title block and its projection. "
                     "Views and dimensions stay."));
    if (!panel.Run()) {
        return;
    }
    const bool isStandard = from->currentIndex() == 1;
    Drawing chosen = drawing::NewDrawing();
    if (!isStandard) {
        const QString file = files::OpenFileName(&workspace_, tr("Open Template"), QString(), TemplateFilter());
        if (file.isEmpty()) {
            return;
        }
        auto read = drawing::ReadTemplate(ToPath(PickedFile(file).ReadablePath()));
        if (!read) {
            workspace_.Refuse(tr("%1 was not opened. %2").arg(NameWithEnding(file), QString::fromStdString(read.error)));
            return;
        }
        chosen = std::move(read.value);
    }
    if (start->isChecked()) {
        RememberStart(isStandard ? nullptr : &chosen);
    }
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    workspace_.drawingCanvas_->Edit(tr("Open Template"), [&](Drawing& drawing, Sheet& sheet) {
        drawing::UseTemplate(drawing, sheet, chosen, [&model](const Sheet& on, const View& view) { return model.Geometry(on, view)->Center(); });
    });
    emit workspace_.StatusMessage(start->isChecked() ? tr("The sheet uses the template now, and new drawings start with it.")
                                                     : tr("The sheet uses the template now."));
}

void DrawingSheetCommands::OnSaveTemplate() {
    workspace_.GoToSheet();
    ParameterDialog panel(tr("Save Template"), &workspace_);
    auto* start = panel.AddCheck(QStringLiteral("start"), tr("Start new drawings with it"), true);
    panel.AddNote(QStringLiteral("note"))
        ->setText(tr("The template keeps the paper, the projection, the title block, the notes without an arrow, and the tables of parts "
                     "and revisions. It leaves out what is typed into the title block, such as names."));
    if (!panel.Run()) {
        return;
    }
    const QString file = AskWhereToSave(&workspace_, tr("Save Template"), tr("Sheet"), TemplateFilter(), kSuffix);
    if (file.isEmpty()) {
        return;
    }
    const Drawing made = drawing::MakeTemplate(workspace_.drawing_.Get(), workspace_.drawingCanvas_->CurrentSheet());
    const auto written = WritePickedFile(
        file, [&made](const std::filesystem::path& path) { return drawing::WriteTemplate(made, path); });
    if (written && start->isChecked()) {
        RememberStart(&made);
    }
    workspace_.ReportFile(written, tr("Saved the template: %1").arg(ShownFile(file)));
}

void DrawingSheetCommands::OnTitleBlock() {
    workspace_.GoToSheet();
    enum { kRead,
           kStandard,
           kWrite };
    ParameterDialog panel(tr("Title Block"), &workspace_);
    auto* what = panel.AddChoice(QStringLiteral("titleBlock"), tr("Title block:"),
                                 {tr("My own, from a DXF file"), tr("Standard"), tr("Save this one as DXF")});
    auto* note = panel.AddNote(QStringLiteral("note"));
    const auto explain = [&]() {
        const QString names = QStringLiteral("<TITLE>, <NUMBER>, <AUTHOR>, <MATERIAL>, <DATE>, <SCALE>, <REVISION>, <SHEET>, <SHEETS>");
        note->setTextFormat(Qt::PlainText);
        note->setText(what->currentIndex() == kRead
                          ? tr("Draw the title block in millimeters or inches. It goes to the lower right corner of the sheet. These texts are "
                               "replaced by their values: %1. Any other name in angle brackets gets its own line in Sheet Setup.")
                                .arg(names)
                      : what->currentIndex() == kStandard
                          ? tr("All sheets get the title block of Spark Designer again.")
                          : tr("Writes the title block of this sheet to a DXF file. Change it in a program that draws DXF files, then come back "
                               "here and choose the file."));
    };
    connect(what, &QComboBox::currentIndexChanged, &panel, explain);
    explain();
    if (!panel.Run()) {
        return;
    }
    const auto shown = workspace_.drawingCanvas_->CurrentSheet().block;
    std::shared_ptr<const drawing::OwnTitleBlock> block;
    int leftOut = 0;
    if (what->currentIndex() == kWrite) {
        const QString file = AskWhereToSave(&workspace_, tr("Save Title Block"), tr("Title Block"), DxfFilter(), QStringLiteral("dxf"));
        if (!file.isEmpty()) {
            workspace_.ReportFile(WritePickedFile(file, [&shown](const std::filesystem::path& path) {
                                      return drawing::WriteTitleBlockDxf(shown.get(), path);
                                  }),
                                  tr("Saved the title block: %1").arg(ShownFile(file)));
        }
        return;
    }
    if (what->currentIndex() == kRead) {
        const QString file = files::OpenFileName(&workspace_, tr("Open Title Block"), QString(), DxfFilter());
        if (file.isEmpty()) {
            return;
        }
        auto read = drawing::ReadTitleBlockDxf(ToPath(PickedFile(file).ReadablePath()));
        if (!read) {
            workspace_.Refuse(tr("%1 was not opened. %2").arg(NameWithEnding(file), QString::fromStdString(read.error)));
            return;
        }
        for (const auto& sheet : workspace_.drawing_.Get().sheets) {
            if (!drawing::Fits(read.value.block, sheet)) {
                workspace_.Refuse(tr("The title block is %1 x %2. That is too large for %3.")
                                      .arg(viewport::LengthText(read.value.block.width, workspace_.Unit(), 0), viewport::LengthText(read.value.block.height, workspace_.Unit(), 0))
                                      .arg(QString::fromStdString(sheet.name)));
                return;
            }
        }
        leftOut = read.value.leftOut;
        block = std::make_shared<const drawing::OwnTitleBlock>(std::move(read.value.block));
    }
    const bool asksMore = block && !drawing::ExtraFields(*block).empty();
    workspace_.drawingCanvas_->Edit(tr("Title Block"), [&](Drawing& drawing, Sheet&) { drawing::SetTitleBlock(drawing, block); });
    if (leftOut > 0) {
        workspace_.Refuse(tr("The title block is on the sheets, but %1 things in the file can't be shown, such as pictures and hatches.").arg(leftOut));
    } else {
        emit workspace_.StatusMessage(asksMore ? tr("The title block is on the sheets. Fill in its fields in Sheet Setup.")
                                               : tr("The title block is on the sheets."));
    }
}

} // namespace spark3d::ui::desktop
