// The sheets of a drawing.
#include "drawing_sheet_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_command_parts.hpp"
#include "drawing_file_models.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/drawing/template.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QTabBar>

#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Drawing;
using drawing::Sheet;

// --- Sheets ---

void DrawingSheetCommands::OnNewSheet() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->Edit(tr("New Sheet"), [](Drawing& drawing, Sheet&) { drawing::AddSheet(drawing); });
    workspace_.sheetTabs_->setCurrentIndex(workspace_.sheetTabs_->count() - 1);
    workspace_.drawingCanvas_->FitAll();
}

void DrawingSheetCommands::OnDeleteSheet() {
    if (workspace_.drawing_.Get().sheets.size() < 2) {
        return;
    }
    const auto index = workspace_.drawingCanvas_->SheetIndex();
    workspace_.drawingCanvas_->Edit(tr("Delete Sheet"), [index](Drawing& drawing, Sheet&) { drawing.sheets.erase(drawing.sheets.begin() + index); });
}

void DrawingSheetCommands::OnSheetSetup() { EditSheet(true); }

void DrawingSheetCommands::OnEditSheet() { EditSheet(false); }

/// The panel of the sheet that is shown, with or without what all sheets share.
void DrawingSheetCommands::EditSheet(bool withDrawing) {
    workspace_.GoToSheet();
    const Drawing old = workspace_.drawing_.Get();
    const Sheet& sheet = workspace_.drawingCanvas_->CurrentSheet();
    const auto info = workspace_.DrawingInfo();
    const auto& model = workspace_.drawingCanvas_->CurrentModel();

    const QString command = withDrawing ? tr("Sheet Setup") : tr("Edit Sheet");
    ParameterDialog panel(command, &workspace_);
    auto* name = panel.AddText(QStringLiteral("sheetName"), tr("Sheet name:"), QString::fromStdString(sheet.name));
    QStringList sizes;
    std::vector<drawing::SheetSize> papers;
    int current = -1;
    for (const auto& size : drawing::kSheetSizes) {
        const auto isPaper = [&](double width, double height) { return std::abs(size.width - width) < 0.01 && std::abs(size.height - height) < 0.01; };
        if (size.width < size.height) {
            continue; // Portrait is a choice of its own.
        }
        if (isPaper(sheet.width, sheet.height) || isPaper(sheet.height, sheet.width)) {
            current = static_cast<int>(papers.size());
        }
        papers.push_back(size);
        sizes << QString::fromLatin1(size.name);
    }
    auto* size = panel.AddChoice(QStringLiteral("sheetSize"), tr("Paper:"), sizes);
    size->setCurrentIndex(current);
    auto* way = panel.AddChoice(QStringLiteral("paperOrientation"), tr("Orientation:"), {tr("Landscape"), tr("Portrait")});
    way->setCurrentIndex(sheet.height > sheet.width ? 1 : 0);
    auto* corner = panel.AddChoice(QStringLiteral("blockCorner"), tr("Title block:"), {tr("Lower right"), tr("Lower left"), tr("Upper right"), tr("Upper left")});
    corner->setCurrentIndex(static_cast<int>(sheet.corner));
    auto* ownRevision = panel.AddText(QStringLiteral("sheetRevision"), tr("Sheet revision:"), QString::fromStdString(sheet.revision));
    ownRevision->setToolTip(tr("Only for this sheet. An empty field takes the revision of the drawing."));
    ownRevision->setPlaceholderText(QString::fromStdString(old.titleBlock.revision.empty() ? drawing::LastRevision(old) : old.titleBlock.revision));
    auto* uncounted = panel.AddCheck(QStringLiteral("uncounted"), tr("Leave out of the count"), !sheet.isCounted);
    auto* unprinted = panel.AddCheck(QStringLiteral("unprinted"), tr("Leave out of prints and PDF files"), !sheet.isPrinted);
    auto* projection = panel.AddChoice(QStringLiteral("projection"), tr("Projection:"),
                                       {tr("Third angle (ASME)"), tr("First angle (ISO)")});
    projection->setCurrentIndex(static_cast<int>(old.projection));
    auto* standard = panel.AddChoice(QStringLiteral("standard"), tr("Dimensions:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard->setCurrentIndex(static_cast<int>(old.standard));
    auto* zones = panel.AddCheck(QStringLiteral("zones"), tr("Zones along the border"), old.zones);
    const auto field = [&](const char* id, const QString& label, const std::string& value, const std::string& usual = {}) {
        auto* line = panel.AddText(QString::fromLatin1(id), label, QString::fromStdString(value));
        line->setPlaceholderText(QString::fromStdString(usual));
        return line;
    };
    const auto property = [&](const std::string& key, const std::string& otherwise = {}) {
        const auto it = info.properties.find(key);
        return it == info.properties.end() ? otherwise : it->second;
    };
    auto* title = field("title", tr("Title:"), old.titleBlock.title, property("TITLE", info.title));
    auto* number = field("number", tr("Drawing no.:"), old.titleBlock.number, property("PART NUMBER", info.title));
    auto* author = field("author", tr("Drawn by:"), old.titleBlock.author, property("DESIGNER"));
    auto* revision = field("revision", tr("Revision:"), old.titleBlock.revision, property("REVISION"));
    auto* date = field("date", tr("Date:"), old.titleBlock.date, info.date);
    auto* tolerances = field("tolerances", tr("Tolerances:"), old.titleBlock.tolerances,
                             info.tolerances.empty() ? std::string("X.X \u00b1...; X.XX \u00b1...; ANGLES \u00b1...") : info.tolerances);
    tolerances->setToolTip(tr("What a size without a tolerance of its own may be off. Separate several with a semicolon. "
                              "An empty field takes the general tolerance of the model."));
    std::vector<std::pair<std::string, QLineEdit*>> others;
    if (sheet.block) {
        for (const auto& own : drawing::ExtraFields(*sheet.block)) {
            const auto typed = old.titleBlock.more.find(own);
            const QString label = QString::fromStdString(own);
            others.emplace_back(own, panel.AddText(QStringLiteral("own") + label, tr("%1:").arg(label.left(1) + label.mid(1).toLower()),
                                                   typed == old.titleBlock.more.end() ? QString() : QString::fromStdString(typed->second)));
            others.back().second->setPlaceholderText(QString::fromStdString(property(own)));
        }
    }

    if (!withDrawing) {
        for (QWidget* shared : std::initializer_list<QWidget*>{projection, standard, zones, title, number, author, revision, date, tolerances}) {
            panel.SetShown(shared, false);
        }
        for (const auto& [own, line] : others) {
            panel.SetShown(line, false);
        }
    }

    const auto change = [&](Drawing& drawing, Sheet& shown) {
        if (!name->text().trimmed().isEmpty()) {
            shown.name = name->text().trimmed().toStdString();
        }
        drawing::SetCorner(shown, static_cast<drawing::BlockCorner>(corner->currentIndex()));
        shown.revision = ownRevision->text().trimmed().toStdString();
        shown.isCounted = !uncounted->isChecked();
        shown.isPrinted = !unprinted->isChecked();
        drawing::SetProjection(drawing, static_cast<drawing::Projection>(projection->currentIndex()), Centers(model));
        drawing.standard = static_cast<drawing::DimensionStandard>(standard->currentIndex());
        drawing.zones = zones->isChecked();
        if (size->currentIndex() >= 0) {
            const auto& paper = papers[static_cast<std::size_t>(size->currentIndex())];
            const bool isUpright = way->currentIndex() == 1;
            drawing::ResizeSheet(shown, isUpright ? paper.height : paper.width, isUpright ? paper.width : paper.height);
        }
        drawing.titleBlock = {title->text().trimmed().toStdString(), number->text().trimmed().toStdString(),
                              author->text().trimmed().toStdString(), revision->text().trimmed().toStdString(),
                              date->text().trimmed().toStdString(), tolerances->text().trimmed().toStdString(), drawing.titleBlock.more};
        for (const auto& [own, line] : others) {
            drawing.titleBlock.more[own] = line->text().trimmed().toStdString();
        }
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        Drawing next = workspace_.drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
        workspace_.drawingCanvas_->SetPreview(std::move(next));
    });
    workspace_.drawingCanvas_->SetPreview(workspace_.drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(command, change);
    }
}

} // namespace spark3d::ui::desktop
